#include "Esp32TaskRunner.h"

#if defined(ESP32) && __has_include(<freertos/FreeRTOS.h>) && __has_include(<freertos/task.h>)

#include <Arduino.h>

bool Esp32TaskRunner::begin(const char* name,
                            uint32_t stackWords,
                            UBaseType_t priority,
                            BaseType_t core,
                            StepFn step,
                            void* userData) {
  stop();
  if (step == nullptr || stackWords == 0) {
    return false;
  }
  _step = step;
  _userData = userData;
  _stopRequested = false;
  _running = false;

  BaseType_t status = pdFAIL;
#if defined(ESP32)
  status = xTaskCreatePinnedToCore(taskMain,
                                   name == nullptr ? "KinopioIo" : name,
                                   stackWords,
                                   this,
                                   priority,
                                   &_taskHandle,
                                   core);
#else
  status = xTaskCreate(taskMain,
                       name == nullptr ? "KinopioIo" : name,
                       stackWords,
                       this,
                       priority,
                       &_taskHandle);
#endif
  return status == pdPASS;
}

void Esp32TaskRunner::stop() {
  if (_taskHandle == nullptr) {
    _running = false;
    _stopRequested = false;
    return;
  }
  _stopRequested = true;
  const uint32_t startedAt = millis();
  while (_running && static_cast<uint32_t>(millis() - startedAt) < 1000) {
    delay(1);
  }
  if (_taskHandle != nullptr) {
    vTaskDelete(_taskHandle);
    _taskHandle = nullptr;
  }
  _running = false;
  _stopRequested = false;
}

void Esp32TaskRunner::taskMain(void* context) {
  Esp32TaskRunner* runner = static_cast<Esp32TaskRunner*>(context);
  if (runner == nullptr) {
    vTaskDelete(nullptr);
    return;
  }

  runner->_running = true;
  while (!runner->_stopRequested) {
    runner->_step(runner->_userData);
    vTaskDelay(1);
  }
  runner->_running = false;
  runner->_taskHandle = nullptr;
  vTaskDelete(nullptr);
}

#endif
