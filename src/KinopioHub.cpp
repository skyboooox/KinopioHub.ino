#include "KinopioHub.h"

#include "L2_Core/KinopioRuntime.h"
#include "L3_Business/KinopioSubjects.h"

KinopioResponder::KinopioResponder(KinopioRuntime* runtime, const char* replyTo)
    : _runtime(runtime), _replyTo(replyTo) {}

bool KinopioResponder::replyJson(const char* json) {
  return replyJson(json, json == nullptr ? 0 : strlen(json));
}

bool KinopioResponder::replyJson(const char* json, size_t length) {
  if (_runtime == nullptr || _replyTo == nullptr || _replied) {
    return false;
  }
  _replied = _runtime->replyJson(_replyTo, json, length);
  return _replied;
}

KinopioHub::KinopioHub(Client& client) : _client(&client) {
  _runtime = new KinopioRuntime(client);
}

#if __has_include(<WiFiClientSecure.h>)
KinopioHub::KinopioHub(WiFiClientSecure& client) : _client(&client), _tlsClient(&client) {
  _runtime = new KinopioRuntime(client);
}
#endif

KinopioHub::~KinopioHub() {
  if (_runtime != nullptr) {
    delete _runtime;
    _runtime = nullptr;
  }
}

bool KinopioHub::begin(const char* host, uint16_t port, const KinopioHubConfig& config) {
  return _runtime != nullptr && _runtime->begin(host, port, config);
}

void KinopioHub::loop() {
  if (_runtime != nullptr) {
    _runtime->loop();
  }
}

void KinopioHub::stop() {
  if (_runtime != nullptr) {
    _runtime->stop();
  }
}

bool KinopioHub::connected() const {
  return _runtime != nullptr && _runtime->connected();
}

bool KinopioHub::publishJson(const char* subject, const char* json, const char* replyTo) {
  return publishJson(subject, json, json == nullptr ? 0 : strlen(json), replyTo);
}

bool KinopioHub::publishJson(const char* subject, const char* json, size_t length, const char* replyTo) {
  return _runtime != nullptr && _runtime->publishJson(subject, json, length, replyTo);
}

bool KinopioHub::pub(const char* scope, const char* variable, const char* json) {
  char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  return KinopioSubjects::compose(scope, variable, subject, sizeof(subject)) && publishJson(subject, json);
}

bool KinopioHub::subscribe(const char* subject, KinopioMessageCallback callback, void* userData, const char* queue) {
  return _runtime != nullptr && _runtime->subscribe(subject, callback, userData, queue);
}

bool KinopioHub::sub(const char* scope, const char* variable, KinopioMessageCallback callback, void* userData, const char* queue) {
  char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  return KinopioSubjects::compose(scope, variable, subject, sizeof(subject)) && subscribe(subject, callback, userData, queue);
}

bool KinopioHub::request(const char* subject,
                         const char* json,
                         KinopioReplyCallback callback,
                         void* userData,
                         uint32_t timeoutMs) {
  return _runtime != nullptr && _runtime->request(subject, json, json == nullptr ? 0 : strlen(json), callback, userData, timeoutMs);
}

bool KinopioHub::req(const char* scope,
                     const char* variable,
                     const char* json,
                     KinopioReplyCallback callback,
                     void* userData,
                     uint32_t timeoutMs) {
  char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  return KinopioSubjects::compose(scope, variable, subject, sizeof(subject)) &&
         request(subject, json, callback, userData, timeoutMs);
}

bool KinopioHub::serve(const char* subject, KinopioServiceCallback callback, void* userData, const char* queue) {
  return _runtime != nullptr && _runtime->serve(subject, callback, userData, queue);
}

bool KinopioHub::serve(const char* scope, const char* variable, KinopioServiceCallback callback, void* userData) {
  char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  return KinopioSubjects::compose(scope, variable, subject, sizeof(subject)) && serve(subject, callback, userData, nullptr);
}

KinopioError KinopioHub::lastError() const {
  return _runtime == nullptr ? KinopioError::State : _runtime->lastError();
}

const char* KinopioHub::lastErrorMessage() const {
  return _runtime == nullptr ? "runtime missing" : _runtime->lastErrorMessage();
}
