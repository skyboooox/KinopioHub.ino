#include <WiFi.h>
#include <time.h>
#include <sys/time.h>
#include <KinopioHub.h>
#include <core/Protocol.h>
#include <KinopioTestConfig.h>
#include <deque>

kinopio::Hub* hub = nullptr;
String input;

// Fixture-only state is bounded separately from SDK messaging queues.
std::map<std::string, kinopio::Subscription> messageSubscriptions;
std::map<std::string, kinopio::Request> messageRequests;
std::deque<std::string> receivedMessages;
size_t receivedMessageBytes=0, receivedMessageDrops=0;
struct PendingRegistration { std::string id,key; };
std::vector<PendingRegistration> registrations;
struct DeferredReply { uint32_t at; kinopio::Completion completion; std::shared_ptr<JsonDocument> value; };
std::vector<DeferredReply> deferredReplies;
uint32_t maxLoopMs=0;
void emitResult(const std::string& id, JsonVariantConst value, const std::string& error="") {
  JsonDocument out, identity;
  kinopio::protocol::parse(identity,id);
  out["id"]=identity.as<JsonVariantConst>();
  if(error.empty())out["result"]=value;else out["error"]=error;
  Serial.println(kinopio::protocol::json(out.as<JsonVariantConst>()).c_str());
}
void captureMessage(const std::string& key,JsonVariantConst data,const std::string& topic) {
  JsonDocument d;d["key"]=key;d["data"]=data;d["topic"]=topic;
  auto text=kinopio::protocol::json(d.as<JsonVariantConst>());
  if(receivedMessages.size()>=16 || receivedMessageBytes+text.size()>16384){++receivedMessageDrops;return;}
  receivedMessageBytes+=text.size();receivedMessages.push_back(std::move(text));
}
void messageLoop() {
  for(auto i=registrations.begin();i!=registrations.end();) {
    auto found=messageSubscriptions.find(i->key);
    auto status=found==messageSubscriptions.end()?kinopio::MessageStatus():found->second.status();
    if(found==messageSubscriptions.end()||status.ready||status.closed) {
      JsonDocument d;d["key"]=i->key;d["ready"]=status.ready;
      emitResult(i->id,d.as<JsonVariantConst>(),status.ready?"":status.error.empty()?"CLOSED":status.error);i=registrations.erase(i);
    }else ++i;
  }
  for(auto i=deferredReplies.begin();i!=deferredReplies.end();) {
    if(!i->completion.pending())i=deferredReplies.erase(i);
    else if(int32_t(millis()-i->at)>=0){i->completion.complete(i->value->as<JsonVariantConst>());i=deferredReplies.erase(i);}
    else ++i;
  }
  for(auto i=messageRequests.begin();i!=messageRequests.end();)if(!i->second.pending())i=messageRequests.erase(i);else ++i;
}
bool messageCommand(JsonDocument& request, JsonDocument& response) {
  const std::string op=request["op"].as<std::string>();
  const std::string key=request["key"]|"default",id=kinopio::protocol::json(request["id"]);
  auto variable=hub->var(request["name"]|"battery");
  if(op=="msg_sub"||op=="msg_handle") {
    if(messageSubscriptions.count(key)||messageSubscriptions.size()>=32){response["error"]="FIXTURE_SUBSCRIPTION_LIMIT";return false;}
    if(!request["replyHeaders"].isUnbound()||!request["headers"].isUnbound()||!request["queue"].isUnbound()||!request["pendingMessages"].isUnbound()||!request["pendingBytes"].isUnbound()){response["error"]="UNSUPPORTED_OPTION";return false;}
    auto specification=std::make_shared<JsonDocument>();
    kinopio::protocol::parse(*specification,kinopio::protocol::json(request.as<JsonVariantConst>()));
    kinopio::Subscription sub;
    if(op=="msg_sub")sub=variable.sub([key,specification](JsonVariantConst data,kinopio::MessageContext& context){
      captureMessage(key,data,context.topic);
      for(JsonVariantConst value:(*specification)["replies"].as<JsonArrayConst>())context.reply(value);
    });
    else sub=variable.handle([key,specification](JsonVariantConst data,kinopio::HandlerContext& context){
      captureMessage(key,data,context.topic());
      JsonDocument out;
      if((*specification)["echo"]|false)out.set(data);
      else out.set((*specification)["response"].as<JsonVariantConst>());
      if((*specification)["fail"]|false){context.defer().fail();return out;}
      const uint32_t delay=(*specification)["delayMs"]|0U;
      if(delay) {
        auto completion=context.defer();
        if(deferredReplies.size()>=16)completion.fail();
        else {auto value=std::make_shared<JsonDocument>();kinopio::protocol::parse(*value,kinopio::protocol::json(out.as<JsonVariantConst>()));deferredReplies.push_back({millis()+delay,completion,value});}
      }
      return out;
    });
    if(!sub){response["error"]=hub->lastError();return false;}
    messageSubscriptions[key]=sub;registrations.push_back({id,key});return true;
  }
  if(op=="msg_unsubscribe") {
    auto found=messageSubscriptions.find(key);response["result"]=found!=messageSubscriptions.end()&&found->second.unsubscribe();if(found!=messageSubscriptions.end())messageSubscriptions.erase(found);return false;
  }
  if(op=="msg_pub") {
    if(!request["headers"].isUnbound()){response["error"]="UNSUPPORTED_OPTION";return false;}
    bool ok=variable.pub(request["data"].as<JsonVariantConst>());
    if(ok)response["result"]=true;else response["error"]=hub->lastError();return false;
  }
  if(op=="msg_req") {
    if(messageRequests.count(key)||messageRequests.size()>=8){response["error"]="FIXTURE_REQUEST_LIMIT";return false;}
    kinopio::RequestOptions options;options.timeout=request["timeoutMs"]|3000U;
    if(!request["maxReplies"].isUnbound()||!request["maxBytes"].isUnbound()||!request["details"].isUnbound()||!request["headers"].isUnbound()){response["error"]="UNSUPPORTED_OPTION";return false;}
    auto operation=variable.request(request["data"].as<JsonVariantConst>(),[id](JsonVariantConst data,const std::string& error){emitResult(id,data,error);},options);
    if(operation.pending())messageRequests[key]=operation;return true;
  }
  if(op=="msg_cancel") {auto found=messageRequests.find(key);response["result"]=found!=messageRequests.end()&&found->second.cancel();return false;}
  if(op=="msg_received") {
    auto array=response["result"]["messages"].to<JsonArray>();
    for(auto& text:receivedMessages){JsonDocument d;kinopio::protocol::parse(d,text);array.add(d.as<JsonVariantConst>());}
    response["result"]["dropped"]=receivedMessageDrops;
    receivedMessages.clear();receivedMessageBytes=0;return false;
  }
  if(op=="msg_status") {
    response["result"]["messaging"]=hub->status()["messaging"];
    auto found=messageSubscriptions.find(key);if(found!=messageSubscriptions.end()) {
      auto status=found->second.status();auto row=response["result"]["subscription"].to<JsonObject>();
      row["ready"]=status.ready;row["closed"]=status.closed;row["draining"]=status.draining;row["pendingMessages"]=status.pendingMessages;row["pendingBytes"]=status.pendingBytes;row["inFlightHandlers"]=status.inFlightHandlers;row["droppedMessages"]=status.droppedMessages;row["error"]=status.error;
    }
    response["result"]["maxLoopMs"]=maxLoopMs;return false;
  }
  if(op=="msg_drain") {
    auto callback=[id](const std::string& error){JsonDocument yes;yes.set(true);emitResult(id,yes.as<JsonVariantConst>(),error);};
    const auto timeout=request["timeoutMs"]|5000U;bool ok;
    if(!request["key"].isUnbound()){response["error"]="UNSUPPORTED_OPTION";return false;}
    ok=hub->drain(callback,timeout);
    if(!ok){response["error"]=hub->lastError();return false;}return true;
  }
  response["error"]="Unknown message operation";return false;
}

void resources(JsonObject result) {
  result["freeHeap"] = ESP.getFreeHeap();
  result["minFreeHeap"] = ESP.getMinFreeHeap();
  result["maxAllocHeap"] = ESP.getMaxAllocHeap();
  result["sketchSize"] = ESP.getSketchSize();
  result["freeSketchSpace"] = ESP.getFreeSketchSpace();
}

void reply(JsonDocument& request) {
  JsonDocument response;
  response["id"] = request["id"];
  const String op = request["op"] | "";
  if (op == "configure") {
    if (hub) { hub->close(); delete hub; }
    messageSubscriptions.clear();messageRequests.clear();registrations.clear();deferredReplies.clear();receivedMessages.clear();receivedMessageBytes=receivedMessageDrops=maxLoopMs=0;
    hub = request["namespace"].isUnbound() ? new kinopio::Hub()
        : new kinopio::Hub(request["namespace"].as<std::string>());
    kinopio::Config config;
    config.server = request["server"] | "";
    config.token = request["token"] | "";
    config.user = request["user"] | "";
    config.password = request["password"] | "";
    config.caCertificate = request["caCertificate"] | "";
    config.tlsFirst = request["tlsFirst"] | true;
    config.group = request["group"] | "default";
    for (JsonVariantConst endpoint : request["upstreams"].as<JsonArrayConst>()) {
      if (endpoint.is<const char*>()) config.upstreams.emplace_back(endpoint.as<const char*>());
    }
    config.maxMemoryBytes = request["maxMemoryBytes"] | config.maxMemoryBytes;
    config.maxVariables = request["maxVariables"] | config.maxVariables;
    config.maxValueBytes = request["maxValueBytes"] | config.maxValueBytes;
    config.maxMessageBytes = request["maxMessageBytes"] | config.maxMessageBytes;
    if (!hub->begin(config)) response["error"] = hub->lastError();
    else response["result"] = true;
  } else if (op == "handles") {
    kinopio::Config config;
    config.server = "nats://127.0.0.1:4222";
    auto temporary = new kinopio::Hub();
    temporary->begin(config);
    temporary->disconnect();
    auto variable = temporary->var("lifetime");
    auto sameVariable = temporary->var("lifetime");
    response["result"]["initialSet"] = variable.set(1);
    delete temporary;
    response["result"]["expiredExists"] = variable.exists();
    response["result"]["expiredSet"] = variable.set(2);
    response["result"]["expiredCopySet"] = sameVariable.set(3);
    kinopio::Hub callbackHub;
    callbackHub.begin(config);
    callbackHub.disconnect();
    auto watched = callbackHub.var("callback");
    bool invoked = false;
    watched.watch([&](const kinopio::Variable& value) {
      if (value.exists()) { invoked = true; callbackHub.close(); }
    });
    watched.set(1);
    response["result"]["callbackInvoked"] = invoked;
    response["result"]["callbackClosed"] = callbackHub.status()["connection"] == "closed";
  } else if (op == "clock") {
    if (request["unixTime"].is<int64_t>()) {
      timeval now = {};
      now.tv_sec = request["unixTime"].as<int64_t>();
      settimeofday(&now, nullptr);
    }
    if (request["start"] | false) {
      const char* server = request["server"] | "pool.ntp.org";
      configTime(0, 0, server);
    }
    response["result"]["unixTime"] = static_cast<int64_t>(time(nullptr));
    response["result"]["ready"] = time(nullptr) >= 1700000000;
  } else if (op == "wifiDisconnect") {
    WiFi.setAutoReconnect(false);
    response["result"] = WiFi.disconnect(false, false);
  } else if (op == "wifiReconnect") {
    WiFi.setAutoReconnect(true);
    response["result"] = WiFi.reconnect();
  } else if (op == "wifi") {
    response["result"]["connected"] = WiFi.status() == WL_CONNECTED;
    response["result"]["address"] = WiFi.localIP().toString();
    resources(response["result"]["resources"].to<JsonObject>());
  } else if (op == "reboot") {
    response["result"] = true;
    Serial.println(kinopio::protocol::json(response.as<JsonVariantConst>()).c_str()); Serial.flush();
    ESP.restart(); return;
  } else if (!hub) {
    response["error"] = "Configure the SDK first";
  } else if (op.startsWith("msg_")) {
    if (messageCommand(request,response)) return;
  } else {
    auto variable = hub->var(request["name"].isUnbound() ? "battery" : request["name"].as<std::string>());
    if (op == "ownership") {
      auto owned=hub->var(request["name"]|"ownership");
      char storage[32]="owned nested original";
      const char (&linked)[32]=storage;
      JsonDocument source;source["nested"]["text"]=linked;
      response["result"]["inputLinked"]=source["nested"]["text"].as<const char*>()==storage;
      response["result"]["set"]=owned.setValue(source.as<JsonVariantConst>());
      const auto counter=owned.versionCounter();
      strcpy(storage,"changed input");source.clear();
      auto snapshot=owned.get();
      response["result"]["retained"]=snapshot["nested"]["text"]=="owned nested original";
      snapshot["nested"]["text"]="changed snapshot";
      response["result"]["independent"]=owned.get()["nested"]["text"]=="owned nested original";
      response["result"]["versionUnchanged"]=owned.versionCounter()==counter;
      response["result"]["value"]=owned.get();
    } else if (op == "get") {
      auto result = response["result"].to<JsonObject>();
      result["value"] = variable.value();
      result["exists"] = variable.exists();
      result["pending"] = variable.pending();
      auto version = result["version"].to<JsonObject>();
      version["counter"] = variable.versionCounter();
      version["writer"] = variable.versionWriter();
    } else if (op == "set") {
      response["result"] = variable.set(request["value"].as<JsonVariantConst>());
    } else if (op == "delete" || op == "erase") {
      response["result"] = variable.erase();
    } else if (op == "flush") {
      if (!hub->flush(request["timeoutMs"] | 5000U)) response["error"] = "NATS flush failed: " + hub->lastError();
      else response["result"] = true;
    } else if (op == "status") {
      response["result"] = hub->status();
      resources(response["result"]["resources"].to<JsonObject>());

    } else if (op == "disconnect") {
      hub->disconnect(); response["result"] = true;
    } else if (op == "reconnect") {
      hub->reconnect(); response["result"] = true;
    } else {
      response["error"] = "Unknown operation";
    }
  }
  Serial.println(kinopio::protocol::json(response.as<JsonVariantConst>()).c_str());
}

void setup() {
  Serial.begin(115200);
  WiFi.begin(KINOPIO_WIFI_SSID, KINOPIO_WIFI_PASSWORD);
}

void loop() {
  if (hub) {const auto started=millis();hub->loop();maxLoopMs=std::max(maxLoopMs,uint32_t(millis()-started));messageLoop();}
  while (Serial.available()) {
    const char c = Serial.read();
    if (c == '\n') {
      JsonDocument request;
      if (kinopio::protocol::parse(request, input.c_str())) reply(request);
      input = "";
    } else if (input.length() < 16384) {
      input += c;
    } else {
      input = "";
    }
  }
  delay(1);
}
