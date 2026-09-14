#include "Messaging.h"
#include "Protocol.h"
#include "../transport/NatsTransport.h"
#include <Arduino.h>
#include <algorithm>
#include <utility>
#include <deque>
#include <cstring>
#include <esp_system.h>
#include <esp_heap_caps.h>
namespace kinopio {
namespace {
bool headerName(const std::string& name) {
  if (name.empty()) return false;
  for (unsigned char c : name)
    if (!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9') ||
          (c && std::strchr("!#$%&'*+-.^_`|~",c)!=nullptr))) return false;
  return true;
}
bool topic(const std::string& name, std::string& encoded) {
  if (!protocol::name(name)) return false;
  encoded.clear(); size_t start=0;
  while(start<name.size()) {
    auto end=name.find('.',start); if(end==std::string::npos) end=name.size();
    auto part=name.substr(start,end-start);
    if(part.empty()) return false;
    if(part.find_first_of("*>")!=std::string::npos) return false;
    encoded+=protocol::token(part);
    if(end!=name.size()) encoded+='.';
    start=end+1;
  }
  return !name.empty() && name.back()!='.';
}
bool deadline(uint32_t end) { return int32_t(millis()-end)>=0; }
struct Incoming { std::string subject,payload,reply,headers; size_t bytes() const {return subject.size()+payload.size()+reply.size()+headers.size();} };
}
namespace {
// Validate native NATS headers without retaining application metadata.
bool decodeHeaders(const std::string& wire, int& status) {
  status=0; if(wire.empty()) return true;
  if(wire.size()>1024) return false;
  auto end=wire.find("\r\n");
  if(end==std::string::npos || wire.compare(0,8,"NATS/1.0")) return false;
  if(end>8) {
    if(end<12||wire[8]!=' '||wire[9]<'0'||wire[9]>'9'||wire[10]<'0'||wire[10]>'9'||wire[11]<'0'||wire[11]>'9'||(end>12&&wire[12]!=' ')) return false;
    status=(wire[9]-'0')*100+(wire[10]-'0')*10+wire[11]-'0';
    for(size_t i=12;i<end;++i)if((unsigned char)wire[i]<32||(unsigned char)wire[i]>126)return false;
  }
  size_t start=end+2,entries=0;
  while(start<wire.size()) {
    end=wire.find("\r\n",start); if(end==std::string::npos)return false;
    if(end==start)return end+2==wire.size();
    if(++entries>16)return false;
    auto colon=wire.find(':',start);
    if(colon==std::string::npos||colon>=end||!headerName(wire.substr(start,colon-start)))return false;
    for(size_t i=colon+1;i<end;++i)if((unsigned char)wire[i]<32||(unsigned char)wire[i]>126)return false;
    start=end+2;
  }
  return false;
}
}
struct MessageSubscriptionState {
  std::string name,subject;
  MessageHandler handler; AutoHandler automatic;
  MessageStatus status; int sid=-1;
  bool established=false;
  uint64_t readyReceipt=0;
  uint32_t readyDeadline=0;
  std::deque<Incoming> incoming;
};
struct MessageRequestState {
  int sid=-1; bool done=false,notify=false;
  uint32_t end=0;
  JsonDocument data; std::string error; ReplyHandler callback;
  std::deque<Incoming> incoming;
};
struct MessageCompletionState {
  std::weak_ptr<MessageSubscriptionState> subscription;
  std::string reply; uint64_t generation=0;
  size_t bytes=0; bool done=false,deferred=false,automatic=false;
};
struct Messaging::Impl {
  NatsTransport& transport; std::string prefix,error,drainError;
  MessageLimits limits; bool closed=false,draining=false,drained=false,inHandler=false,online=false;
  uint64_t generation=1,flushReceipt=0;
  uint32_t drainDeadline=0;
  DrainHandler onDrain;
  MessageStatus total;
  std::vector<std::shared_ptr<MessageSubscriptionState>> subscriptions;
  std::vector<std::shared_ptr<MessageRequestState>> requests;
  std::vector<std::shared_ptr<MessageCompletionState>> completions;
  Impl(NatsTransport& t,std::string ns,MessageLimits l):transport(t),prefix("_msg.v1."+protocol::token(ns)+"."),limits(l) {
    total.maxMessages=l.pendingMessages; total.maxBytes=l.pendingBytes;
  }
  bool usable() { if(closed) error="CLOSED"; else if(draining) error="DRAINING"; else if(!transport.connected()) error="DISCONNECTED"; else return true; return false; }
  bool reserve(size_t bytes) {
    if(total.pendingMessages>=limits.pendingMessages || bytes>limits.pendingBytes-total.pendingBytes ||
       heap_caps_get_free_size(MALLOC_CAP_8BIT)<bytes*4+32768) return false;
    ++total.pendingMessages; total.pendingBytes+=bytes;
    return true;
  }
  void release(size_t bytes) { if(total.pendingMessages) --total.pendingMessages; total.pendingBytes-=std::min(bytes,total.pendingBytes); }
  std::string validate(const Incoming& in, int& code) {
    if(in.payload.size()>limits.payloadBytes || in.headers.size()>1024) return "MESSAGE_TOO_LARGE";
    if(!decodeHeaders(in.headers,code)) return "INVALID_HEADERS";
    return "";
  }
  bool send(const std::string& subject,JsonVariantConst value,const std::string& reply) {
    if(!transport.connected()) {error="DISCONNECTED"; return false;}
    if(!protocol::value(value,limits.payloadBytes)) {error=measureJson(value)>limits.payloadBytes?"MESSAGE_TOO_LARGE":"INVALID_MESSAGE"; return false;}
    const auto payloadBytes=measureJson(value);
    if(payloadBytes>transport.maxPayload()){error="MESSAGE_TOO_LARGE";return false;}
    if(heap_caps_get_free_size(MALLOC_CAP_8BIT)<payloadBytes*2+32768){error="MEMORY_FULL";return false;}
    bool ok=transport.publish(subject,protocol::json(value),reply);
    if(!ok) error="TRANSPORT_ERROR";
    return ok;
  }
  void finish(const std::shared_ptr<MessageRequestState>& r,const std::string& err) {
    if(r->done) return;
    transport.unsubscribe(r->sid); r->sid=-1;
    for(auto& in:r->incoming) release(in.bytes()); r->incoming.clear();
    r->done=true; r->notify=true; r->error=err;
  }
  void complete(const std::shared_ptr<MessageCompletionState>& c) {
    if(c->done) return; c->done=true; release(c->bytes);
    if(total.inFlightHandlers) --total.inFlightHandlers;
    if(auto sub=c->subscription.lock()) {
      if(sub->status.inFlightHandlers) --sub->status.inFlightHandlers;
      sub->status.pendingBytes-=std::min(c->bytes,sub->status.pendingBytes);
      if(sub->status.pendingMessages) --sub->status.pendingMessages;
    }
  }
  void discard(const std::shared_ptr<MessageSubscriptionState>& sub) {
    for(auto& in:sub->incoming) {release(in.bytes()); ++sub->status.droppedMessages; ++total.droppedMessages; sub->status.pendingBytes-=std::min(in.bytes(),sub->status.pendingBytes); if(sub->status.pendingMessages) --sub->status.pendingMessages;}
    sub->incoming.clear();
  }
  void attach(const std::shared_ptr<MessageSubscriptionState>& s) {
    std::weak_ptr<MessageSubscriptionState> weak=s;
    s->sid=transport.subscribeMessage(s->subject,[this,weak](const std::string& subject,const std::string& payload,const std::string& reply,const std::string& headers) {
      auto sub=weak.lock(); if(!sub||sub->status.closed||sub->status.draining) return;
      if(sub->automatic && reply.empty()) return;
      Incoming in{subject,payload,reply,headers}; int code;
      auto invalid=validate(in,code);
      if(!invalid.empty()) {error=invalid; ++sub->status.droppedMessages; ++total.droppedMessages; return;}
      if(sub->status.pendingMessages>=sub->status.maxMessages || in.bytes()>sub->status.maxBytes-sub->status.pendingBytes || !reserve(in.bytes())) {
        sub->status.error=error="SLOW_CONSUMER"; ++sub->status.droppedMessages; ++total.droppedMessages; return;
      }
      ++sub->status.pendingMessages; sub->status.pendingBytes+=in.bytes();
      sub->incoming.push_back(std::move(in));
    });
    if(s->sid<0) { s->status.error=error="SUBSCRIPTION_ERROR"; return; }
    s->readyReceipt=transport.beginFlush(); s->readyDeadline=millis()+3000;
  }
};
Messaging::Messaging(NatsTransport& t,std::string ns,MessageLimits limits):impl_(new Impl(t,std::move(ns),limits)) {}
Messaging::~Messaging() {close();}
std::string Messaging::error() const {return impl_->error;}
bool Messaging::draining() const {return impl_->draining;}
bool Messaging::drained() const {return impl_->drained;}
std::string Messaging::drainError() const {return impl_->drainError;}
bool Messaging::inHandler() const {return impl_->inHandler;}
MessageStatus Messaging::status() const {auto s=impl_->total;s.closed=impl_->closed;s.draining=impl_->draining;s.error=impl_->error;for(auto& sub:impl_->subscriptions)if(!sub->status.closed)++s.subscriptions;for(auto& r:impl_->requests)if(!r->done)++s.pendingRequests;return s;}
bool Messaging::publish(const std::string& name,JsonVariantConst value) {
  auto& m=*impl_; if(!m.usable()) return false;
  std::string subject; if(!topic(name,subject)) {m.error="INVALID_TOPIC";return false;}
  return m.send(m.prefix+subject,value,"");
}
Subscription Messaging::subscribe(const std::string& name,MessageHandler handler,AutoHandler automatic) {
  auto& m=*impl_; Subscription out; if(!m.usable()) return out;
  std::string subject;
  if(!topic(name,subject)) {m.error="INVALID_TOPIC";return out;}
  if(!handler&&!automatic) {m.error="INVALID_OPTIONS";return out;}
  size_t count=0;for(auto& s:m.subscriptions) if(!s->status.closed) ++count;
  if(count>=m.limits.subscriptions) {m.error="BUFFER_OVERFLOW";return out;}
  auto s=std::make_shared<MessageSubscriptionState>();
  s->name=name;s->subject=m.prefix+subject;
  s->handler=std::move(handler);s->automatic=std::move(automatic);
  s->status.maxMessages=2;s->status.maxBytes=4096;
  m.attach(s);if(s->sid<0) return out;
  m.subscriptions.push_back(s);out.owner_=shared_from_this();out.state_=s;return out;
}
Request Messaging::request(const std::string& name,JsonVariantConst value,ReplyHandler handler,const RequestOptions& options) {
  auto& m=*impl_; Request out;
  auto r=std::make_shared<MessageRequestState>();r->callback=std::move(handler);
  out.owner_=shared_from_this();out.state_=r;
  auto fail=[&](const std::string& error){r->done=true;r->error=error;m.error=error;if(r->callback)r->callback(r->data.as<JsonVariantConst>(),r->error);return out;};
  if(!m.usable()) return fail(m.error);
  std::string subject;if(!topic(name,subject)) return fail("INVALID_TOPIC");
  if(!options.timeout||options.timeout>2147483647) return fail("INVALID_OPTIONS");
  size_t count=0;for(auto& op:m.requests) if(!op->done) ++count;
  if(count>=m.limits.requests) return fail("BUFFER_OVERFLOW");
  r->end=millis()+options.timeout;
  char random[40];snprintf(random,sizeof(random),"%08lx%08lx%08lx",(unsigned long)esp_random(),(unsigned long)esp_random(),(unsigned long)esp_random());
  std::string inbox=std::string("_INBOX.")+random;
  std::weak_ptr<MessageRequestState> weak=r;
  r->sid=m.transport.subscribeMessage(inbox,[this,weak](const std::string& subject,const std::string& payload,const std::string& reply,const std::string& headers){
    auto r=weak.lock();if(!r||r->done)return;
    Incoming in{subject,payload,reply,headers};auto& m=*impl_;
    if(!m.reserve(in.bytes())) {m.finish(r,"BUFFER_OVERFLOW");return;}
    r->incoming.push_back(std::move(in));
  });
  if(r->sid<0) return fail("SUBSCRIPTION_ERROR");
  m.requests.push_back(r);
  if(!m.send(m.prefix+subject,value,inbox))m.finish(r,m.error);
  return out;
}
bool Messaging::reply(const std::shared_ptr<MessageCompletionState>& c,JsonVariantConst value) {
  auto& m=*impl_;
  if(!c||c->done||c->generation!=m.generation||m.closed) {m.error="CANCELLED";return false;}
  if(c->reply.empty()) {m.error="NO_REPLY_SUBJECT";return false;}
  bool ok=m.send(c->reply,value,"");
  if(!ok&&c->automatic&&(m.error=="INVALID_MESSAGE"||m.error=="MESSAGE_TOO_LARGE"))m.error="HANDLER_ERROR";
  m.complete(c);
  return ok;
}
bool Messaging::fail(const std::shared_ptr<MessageCompletionState>& c) {if(!c||c->done)return false;impl_->error="HANDLER_ERROR";impl_->complete(c);return true;}
bool Messaging::cancel(const std::shared_ptr<MessageRequestState>& r) {if(!r||r->done)return false;impl_->finish(r,"CANCELLED");return true;}
bool Messaging::unsubscribe(const std::shared_ptr<MessageSubscriptionState>& s) {
  if(!s||s->status.closed)return false;
  auto& m=*impl_;m.transport.unsubscribe(s->sid);s->sid=-1;s->status.closed=true;s->status.ready=false;m.discard(s);
  return true;
}
bool Messaging::drain(DrainHandler callback,uint32_t timeout) {
  auto& m=*impl_;if(m.inHandler){m.error="DRAIN_IN_HANDLER";return false;}
  if(m.closed||m.draining||!timeout||timeout>2147483647){m.error="INVALID_OPTIONS";return false;}
  m.draining=true;m.drainDeadline=millis()+timeout;m.onDrain=std::move(callback);
  for(auto& s:m.subscriptions)if(!s->status.closed){m.transport.unsubscribe(s->sid);s->sid=-1;s->status.draining=true;s->status.ready=false;}
  m.flushReceipt=0;
  return true;
}
void Messaging::disconnected() {
  auto& m=*impl_;++m.generation;m.online=false;m.flushReceipt=0;
  for(auto& r:m.requests)m.finish(r,"DISCONNECTED");
  for(auto& c:m.completions)m.complete(c);
  for(auto& s:m.subscriptions){
    if(!s->established&&s->readyReceipt){s->status.closed=true;s->status.error="DISCONNECTED";}
    m.transport.unsubscribe(s->sid);s->sid=-1;s->status.ready=false;s->readyReceipt=0;m.discard(s);
  }
}
void Messaging::close() {
  auto& m=*impl_;if(m.closed)return;
  m.closed=true;
  auto requests=m.requests;auto subscriptions=m.subscriptions;
  for(auto& r:requests)m.finish(r,"CLOSED");
  disconnected();
  for(auto& s:subscriptions)s->status.closed=true;
  for(auto& r:requests)if(r->notify&&r->callback){r->notify=false;auto cb=std::exchange(r->callback, {});cb(r->data.as<JsonVariantConst>(),r->error);}
  if(m.onDrain){auto cb=std::exchange(m.onDrain, {});cb("CLOSED");}
  m.requests.clear();m.completions.clear();m.subscriptions.clear();
}
void Messaging::loop() {
  auto& m=*impl_;if(m.closed)return;
  if(!m.transport.connected()){if(m.online)disconnected();}
  else if(!m.online){
    m.online=true;
    if(m.error=="DISCONNECTED"||m.error=="TRANSPORT_ERROR")m.error.clear();
    for(auto& s:m.subscriptions)if(s->sid<0&&!s->status.closed&&!s->status.draining)m.attach(s);
  }
  const auto start=millis();size_t budget=4;
  // Copies of small bounded handle tables tolerate reentrant cancellation/close.
  auto requests=m.requests;
  for(auto& r:requests){
    while(!r->done&&!r->incoming.empty()&&budget&&uint32_t(millis()-start)<10){
      --budget;Incoming in=std::move(r->incoming.front());r->incoming.pop_front();
      int code=0;auto error=m.validate(in,code);JsonDocument data;
      if(error.empty()&&code==503&&in.payload.empty())error="NO_RESPONDERS";
      if(error.empty()&&(!protocol::parse(data,in.payload,33)||!protocol::value(data.as<JsonVariantConst>(),m.limits.payloadBytes)))error="INVALID_MESSAGE";
      if(!error.empty()){m.release(in.bytes());m.finish(r,error);break;}
      m.release(in.bytes());r->data=std::move(data);m.finish(r,"");
    }
    if(!r->done&&deadline(r->end))m.finish(r,"TIMEOUT");
    if(r->notify){r->notify=false;auto cb=std::exchange(r->callback, {});if(cb)cb(r->data.as<JsonVariantConst>(),r->error);if(m.closed)return;}
  }
  auto subscriptions=m.subscriptions;
  for(auto& s:subscriptions){
    if(s->readyReceipt&&!s->status.ready&&!s->status.draining&&!s->status.closed){
      if(m.transport.flushComplete(s->readyReceipt)){
        s->status.ready=true;s->established=true;s->readyReceipt=0;
        if(s->status.error=="SUBSCRIPTION_TIMEOUT")s->status.error.clear();
        if(m.error=="SUBSCRIPTION_TIMEOUT")m.error.clear();
      } else if(deadline(s->readyDeadline)){
        s->status.error=m.error="SUBSCRIPTION_TIMEOUT";
        // Initial registration fails promptly. An established subscription keeps
        // its one receipt while reconnecting, until PONG or another disconnect.
        if(!s->established)unsubscribe(s);
      }
    }
    if(!s->status.closed&&!s->status.inFlightHandlers&&!s->incoming.empty()&&budget&&uint32_t(millis()-start)<10){
      --budget;Incoming in=std::move(s->incoming.front());s->incoming.pop_front();
      auto c=std::make_shared<MessageCompletionState>();c->subscription=s;c->reply=std::move(in.reply);c->generation=m.generation;c->bytes=in.bytes()+c->reply.size();c->automatic=bool(s->automatic);
      m.completions.push_back(c);++s->status.inFlightHandlers;++m.total.inFlightHandlers;
      JsonDocument data;MessageContext ctx;ctx.owner_=shared_from_this();ctx.state_=c;ctx.topic=s->name;
      if(in.subject!=s->subject||!protocol::parse(data,in.payload,33)||!protocol::value(data.as<JsonVariantConst>(),m.limits.payloadBytes)){m.error="INVALID_MESSAGE";m.complete(c);continue;}
      m.inHandler=true;const auto callbackStart=millis();
#if defined(__cpp_exceptions)
      try {
#endif
      if(s->automatic){HandlerContext hc;hc.context_=ctx;auto result=s->automatic(data.as<JsonVariantConst>(),hc);if(!c->deferred&&!c->done){if(result.overflowed()||!reply(c,result.as<JsonVariantConst>()))m.error="HANDLER_ERROR";}}
      else if(s->handler)s->handler(data.as<JsonVariantConst>(),ctx);
#if defined(__cpp_exceptions)
      } catch (...) { m.error="HANDLER_ERROR";m.complete(c); }
#endif
      m.inHandler=false;
      if(uint32_t(millis()-callbackStart)>10)s->status.error=m.error="SLOW_CONSUMER";
      if(!c->deferred)m.complete(c);
      if(m.closed)return;
    }
    if(s->status.error=="SLOW_CONSUMER"&&s->status.pendingMessages==0)s->status.error.clear();
    if(s->status.draining&&!s->status.closed&&!s->status.pendingMessages)unsubscribe(s);
  }

  m.requests.erase(std::remove_if(m.requests.begin(),m.requests.end(),[](const auto& r){return r->done&&!r->notify;}),m.requests.end());
  m.completions.erase(std::remove_if(m.completions.begin(),m.completions.end(),[](const auto& c){return c->done;}),m.completions.end());
  m.subscriptions.erase(std::remove_if(m.subscriptions.begin(),m.subscriptions.end(),[](const auto& s){return s->status.closed&&!s->status.inFlightHandlers;}),m.subscriptions.end());
  if(m.error=="SLOW_CONSUMER"&&!m.total.pendingMessages)m.error.clear();
  if(m.draining&&!m.drained){
    bool done=m.subscriptions.empty()&&m.requests.empty()&&m.completions.empty();std::string error;
    if(!m.transport.connected()){done=true;error="DISCONNECTED";}
    else if(deadline(m.drainDeadline)){done=true;error="DRAIN_TIMEOUT";}
    if(done&&error.empty()){if(!m.flushReceipt)m.flushReceipt=m.transport.beginFlush();done=m.transport.flushComplete(m.flushReceipt);}
    if(done){m.drained=true;m.drainError=error;auto cb=std::exchange(m.onDrain, {});if(cb)cb(error);}
  }
}
bool Completion::complete(JsonVariantConst value){auto m=owner_.lock();return m&&m->reply(state_,value);}
bool Completion::fail(){auto m=owner_.lock();return m&&m->fail(state_);}
bool Completion::pending()const{return !owner_.expired()&&state_&&!state_->done;}
bool MessageContext::reply(JsonVariantConst value){auto m=owner_.lock();return m&&m->reply(state_,value);}
Completion MessageContext::defer(){Completion c;if(state_&&!state_->done){state_->deferred=true;c.owner_=owner_;c.state_=state_;}return c;}
bool Subscription::unsubscribe(){auto m=owner_.lock();return m&&m->unsubscribe(state_);}
MessageStatus Subscription::status()const{if(state_)return state_->status;MessageStatus s;s.closed=true;s.error="CLOSED";return s;}
bool Request::cancel(){auto m=owner_.lock();return m&&m->cancel(state_);}
bool Request::pending()const{return !owner_.expired()&&state_&&!state_->done;}
} // namespace kinopio
