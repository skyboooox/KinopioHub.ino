#include "KinopioHub.h"
#include "core/Protocol.h"
#include "core/Discovery.h"
#include <cassert>
#include <deque>
#include <iostream>
#include <cstring>
uint32_t testMillis=0;
size_t testFreeHeap=1024*1024;
bool testHoldPongs=false;
using namespace kinopio;
#include "message-vectors.h"
std::string testLastSubject,testLastReply;
// Test-only raw frame injection; the production adapter exposes no outbound headers.
std::string testInjectedHeaders;
bool injectFrame(NatsTransport& transport,const std::string& subject,const std::string& payload,
                 const std::string& reply,const std::string& headers) {
  auto previous=testInjectedHeaders;
  testInjectedHeaders=headers;
  bool ok=transport.publish(subject,payload,reply);
  testInjectedHeaders=std::move(previous);
  return ok;
}
namespace kinopio {
struct NatsTransport::Impl {
  struct Sub {std::string subject;MessageHandler callback;};
  bool active=false; Handler handler; uint64_t generation=0,receipt=0;
  std::map<int,Sub> subs;
  std::deque<std::function<void()>> deliveries;
};
NatsTransport::NatsTransport():impl_(new Impl){}
NatsTransport::~NatsTransport()=default;
bool NatsTransport::begin(const TransportConfig&,Handler handler){end();impl_->active=true;impl_->handler=handler;return true;}
void NatsTransport::end(){impl_->active=false;impl_->subs.clear();impl_->deliveries.clear();++impl_->generation;}
bool NatsTransport::connected()const{return impl_->active;}
std::string NatsTransport::lastError()const{return "DISCONNECTED";}
uint64_t NatsTransport::generation()const{return impl_->generation;}
size_t NatsTransport::maxPayload()const{return 16384;}
uint64_t NatsTransport::beginFlush(){return connected()?++impl_->receipt:0;}
bool NatsTransport::flushComplete(uint64_t r)const{return connected()&&!testHoldPongs&&r&&r<=impl_->receipt;}
bool NatsTransport::flush(uint32_t){assert(false&&"SDK loop must not use synchronous flush");return true;}
bool NatsTransport::subscribe(const std::string&){return connected();}
int NatsTransport::subscribeMessage(const std::string& subject,MessageHandler cb){testLastSubject=subject;int sid=0;while(impl_->subs.count(sid))++sid;impl_->subs.emplace(sid,Impl::Sub{subject,cb});return sid;}
void NatsTransport::unsubscribe(int sid){impl_->subs.erase(sid);}
bool matches(std::string pattern,std::string topic){
  while(true){auto a=pattern.find('.'),b=topic.find('.');auto p=pattern.substr(0,a),t=topic.substr(0,b);if(p==">")return !topic.empty();if(p!="*"&&p!=t)return false;if(a==std::string::npos||b==std::string::npos)return a==b;pattern.erase(0,a+1);topic.erase(0,b+1);}
}
bool NatsTransport::publish(const std::string& subject,const std::string& payload,const std::string& reply){
  const auto headers=testInjectedHeaders;
  testLastSubject=subject;testLastReply=reply;
  if(!connected())return false;bool interest=false;
  for(auto& row:impl_->subs){auto sub=row.second;if(!matches(sub.subject,subject))continue;interest=true;int sid=row.first;
    impl_->deliveries.push_back([this,sid,subject,payload,reply,headers](){auto i=impl_->subs.find(sid);if(i!=impl_->subs.end())i->second.callback(subject,payload,reply,headers);});
  }
  if(!interest&&!reply.empty()&&subject.compare(0,5,"_msg.")==0)injectFrame(*this,reply,"","","NATS/1.0 503\r\n\r\n");
  return true;
}
void NatsTransport::loop(){auto queue=std::move(impl_->deliveries);impl_->deliveries.clear();for(auto& cb:queue)cb();}
Discovery::Discovery(const Config& c):config_(c){}
Discovery::~Discovery()=default;
std::string Discovery::poll(bool){return "";}
}
void tick(Hub& hub,int n=1){while(n--){++testMillis;hub.loop();}}
int main(){
  {
    NatsTransport transport;TransportConfig config;transport.begin(config,{});
    auto messages=std::make_shared<Messaging>(transport,"workshop",MessageLimits());
    JsonDocument data;data.set(1);
    for(auto& vector:messageVectors) {
      bool sent=messages->publish(vector.name,data.as<JsonVariantConst>());assert(sent==vector.publish);
      if(sent)assert(testLastSubject==vector.subject);
      auto sub=messages->subscribe(vector.name,[](JsonVariantConst,MessageContext&){},{});assert(bool(sub)==vector.subscribe);
      if(sub){assert(testLastSubject==vector.subject);sub.unsubscribe();}
      messages->loop();
    }
    int received=0;auto sub=messages->subscribe("raw",[&](JsonVariantConst,MessageContext&){++received;},{});messages->loop();
    injectFrame(transport,"_msg.v1.776f726b73686f70.726177","1","","NATS/1.0\r\nApp: a\r\nApp: b\r\n\r\n");transport.loop();messages->loop();assert(received==1);
    injectFrame(transport,"_msg.v1.776f726b73686f70.726177","1","","NATS/1.0\r\nBad Key: x\r\n\r\n");transport.loop();messages->loop();assert(received==1&&messages->error()=="INVALID_HEADERS");
    std::string tooMany="NATS/1.0\r\n";for(int i=0;i<17;++i)tooMany+="App: x\r\n";tooMany+="\r\n";
    std::string embedded="NATS/1.0\r\nX";embedded+=char(0);embedded+=": y\r\n\r\n";
    for(const auto& headers:std::vector<std::string>{tooMany,embedded,std::string(1025,'a')}){injectFrame(transport,"_msg.v1.776f726b73686f70.726177","1","",headers);transport.loop();messages->loop();assert(received==1);}
    bool invalid=false;auto request=messages->request("raw",data.as<JsonVariantConst>(),[&](JsonVariantConst,const std::string& e){invalid=e=="INVALID_MESSAGE";},{});
    auto inbox=testLastReply;injectFrame(transport,inbox,"not json","","");transport.loop();messages->loop();assert(invalid&&!request.pending());
    bool timed=false;RequestOptions opts;opts.timeout=5;messages->request("raw",data.as<JsonVariantConst>(),[&](JsonVariantConst,const std::string& e){timed=e=="TIMEOUT";},opts);testMillis+=6;transport.loop();messages->loop();assert(timed);
    Completion deferred;sub.unsubscribe();messages->loop();sub=messages->subscribe("raw",{},[&](JsonVariantConst,HandlerContext& c){deferred=c.defer();return JsonDocument();});messages->loop();
    bool disconnected=false;messages->request("raw",data.as<JsonVariantConst>(),[&](JsonVariantConst,const std::string& e){disconnected=e=="DISCONNECTED";},{});transport.loop();messages->loop();assert(deferred.pending());
    transport.end();messages->disconnected();messages->loop();assert(disconnected&&!deferred.pending()&&!deferred.complete(1));assert(messages->status().pendingBytes==0);
    transport.begin(config,{});messages->loop();messages->loop();assert(sub.status().ready);
    // Four requests fit; a fifth fails, and cancellation immediately frees a slot.
    bool overflow=false;std::vector<Request> waiting;
    for(int i=0;i<4;++i){auto r=messages->request("raw",data.as<JsonVariantConst>(),{},{});assert(r.pending());waiting.push_back(r);}
    messages->request("raw",data.as<JsonVariantConst>(),[&](JsonVariantConst,const std::string& e){overflow=e=="BUFFER_OVERFLOW";},{});assert(overflow);
    assert(waiting[0].cancel());auto replacement=messages->request("raw",data.as<JsonVariantConst>(),{},{});assert(replacement.pending());replacement.cancel();for(auto& r:waiting)r.cancel();messages->loop();
    bool closed=false;messages->request("raw",data.as<JsonVariantConst>(),[&](JsonVariantConst,const std::string& e){closed=e=="CLOSED";messages->close();},{});messages->close();assert(closed);
  }
  Hub hub("native");Config config;config.server="nats://localhost:4222";assert(hub.begin(config));tick(hub,3);assert(hub.connected());
  auto state=hub.var("state");char writable[]="owned original";const char (&linked)[sizeof(writable)]=writable;JsonDocument input;input["nested"]["text"]=linked;assert(state.setValue(input.as<JsonVariantConst>()));strcpy(writable,"changed");input.clear();assert(state.value()["nested"]["text"]=="owned original");
  auto copy=state.get();state.erase();assert(copy["nested"]["text"]=="owned original");assert(state.get(42)==42);assert(state.set(nullptr));assert(state.get(42).isNull());assert(state.set(false));assert(state.get(42)==false);assert(state.set(0));assert(state.get(42)==0);assert(state.set(""));assert(state.get(42)=="");
  size_t watched=0;auto id=state.watchValue([&](JsonVariantConst){++watched;});assert(watched==1);state.set(7);assert(watched==2);state.unwatch(id);state.set(8);assert(watched==2);
  auto service=hub.var("service");auto handler=service.handle([](JsonVariantConst data){JsonDocument d;d["value"]=data;return d;});tick(hub);bool done=false;auto request=service.req([&](JsonVariantConst data,const std::string& e){assert(e.empty()&&data["value"].isNull());done=true;});tick(hub,4);assert(done&&!request.pending());handler.unsubscribe();
  bool noResponders=false;service.req([&](JsonVariantConst,const std::string& e){noResponders=e=="NO_RESPONDERS";});tick(hub,3);assert(noResponders);
  auto silent=service.sub([](JsonVariantConst){});tick(hub);bool cancelled=false;auto cancel=service.req([&](JsonVariantConst,const std::string& e){cancelled=e=="CANCELLED";});assert(cancel.cancel());tick(hub);assert(cancelled&&!cancel.pending());silent.unsubscribe();
  {
    auto ignored=service.sub([](JsonVariantConst){});tick(hub);
    RequestOptions options;options.timeout=5;size_t timeouts=0;
    auto onReply=[&](JsonVariantConst,const std::string& e){assert(e=="TIMEOUT");++timeouts;};
    auto empty=service.req(onReply,options);
    auto scalar=service.req(7,onReply,options);
    tick(hub,2);assert(timeouts==0&&empty.pending()&&scalar.pending());
    testMillis+=5;tick(hub);assert(timeouts==2&&!empty.pending()&&!scalar.pending());
    ignored.unsubscribe();
  }
  bool reentry=false;auto nested=service.sub([&](JsonVariantConst){reentry=!hub.drain()&&hub.lastError()=="DRAIN_IN_HANDLER";});tick(hub);service.pub(1);tick(hub,2);assert(reentry);nested.unsubscribe();
  size_t overload=0;auto slow=service.sub([&](JsonVariantConst){++overload;});tick(hub);for(int i=0;i<30;++i)service.pub(i);tick(hub);assert(slow.status().droppedMessages==28);tick(hub,10);assert(overload==2&&slow.status().pendingBytes==0);slow.unsubscribe();
  Completion completion;auto delayed=service.handle([&](JsonVariantConst,HandlerContext& c){completion=c.defer();return JsonDocument();});tick(hub);done=false;service.req([&](JsonVariantConst data,const std::string& e){assert(e.empty()&&data==9);done=true;});tick(hub,2);assert(completion.pending());
  bool drained=false;assert(hub.drain([&](const std::string& e){assert(e.empty());drained=true;}));tick(hub);assert(!drained);assert(completion.complete(9));assert(!completion.complete(10));tick(hub,5);assert(done&&drained&&!hub.connected());
  {
    Hub deadlineHub("deadline");assert(deadlineHub.begin(config));tick(deadlineHub,3);Completion overdue;
    auto responder=deadlineHub.var("raw").handle([&](JsonVariantConst,HandlerContext& c){overdue=c.defer();return JsonDocument();});tick(deadlineHub);
    deadlineHub.var("raw").req([](JsonVariantConst,const std::string& e){assert(e=="CLOSED");});tick(deadlineHub,2);assert(overdue.pending());
    bool timeout=false;assert(deadlineHub.drain([&](const std::string& e){timeout=e=="DRAIN_TIMEOUT";},5));testMillis+=6;tick(deadlineHub);assert(timeout&&!overdue.pending()&&!overdue.complete(1));
  }
  {
    Hub once("once");assert(once.begin(config));tick(once,3);bool second=false;
    auto responder=once.var("raw").sub([&](JsonVariantConst,MessageContext& c){assert(c.reply(1));second=c.reply(2);});tick(once);bool answered=false;
    once.var("raw").req([&](JsonVariantConst v,const std::string& e){assert(e.empty()&&v==1);answered=true;});tick(once,3);assert(answered&&!second);
  }
  {
    NatsTransport transport;TransportConfig tc;transport.begin(tc,{});auto messages=std::make_shared<Messaging>(transport,"capacity",MessageLimits());
    std::vector<Subscription> subscriptions;std::vector<Completion> completions;JsonDocument value;value.set(1);
    for(int i=0;i<16;++i){auto name="service"+std::to_string(i);auto sub=messages->subscribe(name,{},[&](JsonVariantConst,HandlerContext& c){completions.push_back(c.defer());return JsonDocument();});assert(sub);subscriptions.push_back(sub);messages->loop();injectFrame(transport,testLastSubject,"1","_INBOX.external","");transport.loop();messages->loop();}
    assert(completions.size()==16&&messages->status().inFlightHandlers==16&&messages->status().pendingMessages==16);
    assert(!messages->subscribe("extra",[](JsonVariantConst,MessageContext&){},{}));assert(messages->error()=="BUFFER_OVERFLOW");
    assert(subscriptions[0].unsubscribe());auto replacement=messages->subscribe("extra",[](JsonVariantConst,MessageContext&){},{});assert(replacement);
    for(auto& completion:completions)assert(completion.complete(1));messages->loop();assert(messages->status().pendingMessages==0&&messages->status().pendingBytes==0);
  }
  {
    NatsTransport transport;TransportConfig tc;transport.begin(tc,{});
    auto messages=std::make_shared<Messaging>(transport,"reconnect",MessageLimits());
    auto handler=messages->subscribe("work",{},[](JsonVariantConst value,HandlerContext&){JsonDocument reply;reply.set(value);return reply;});
    messages->loop();assert(handler.status().ready);
    transport.end();messages->loop();assert(!handler.status().ready&&!handler.status().closed);
    testHoldPongs=true;transport.begin(tc,{});messages->loop();assert(!handler.status().ready);
    // A connection may disappear again before the reattached SUB receives its PONG.
    transport.end();messages->loop();assert(!handler.status().closed);
    transport.begin(tc,{});messages->loop();testMillis+=3001;messages->loop();assert(!handler.status().closed);
    assert(handler.status().error=="SUBSCRIPTION_TIMEOUT");
    testHoldPongs=false;transport.loop();messages->loop();messages->loop();assert(handler.status().ready);
    assert(handler.status().error.empty()&&messages->error().empty());
    bool replied=false;JsonDocument value;value.set(73);
    auto request=messages->request("work",value.as<JsonVariantConst>(),[&](JsonVariantConst response,const std::string& error){assert(error.empty()&&response==73);replied=true;},{});
    transport.loop();messages->loop();transport.loop();messages->loop();assert(replied&&!request.pending());assert(messages->status().subscriptions==1);
  }
  {
    NatsTransport transport;TransportConfig tc;transport.begin(tc,{});
    auto messages=std::make_shared<Messaging>(transport,"initial",MessageLimits());
    testHoldPongs=true;
    auto interrupted=messages->subscribe("first",[](JsonVariantConst,MessageContext&){},{});messages->loop();
    transport.end();messages->loop();assert(interrupted.status().closed&&interrupted.status().error=="DISCONNECTED");
    transport.begin(tc,{});messages->loop();auto timed=messages->subscribe("second",[](JsonVariantConst,MessageContext&){},{});
    testMillis+=3001;messages->loop();assert(timed.status().closed&&timed.status().error=="SUBSCRIPTION_TIMEOUT");testHoldPongs=false;
  }
  std::cout<<"PASS: basic ownership, exact topics, native headers, single async request, cancellation, deferred generation and bounded hub drain\n";
}
