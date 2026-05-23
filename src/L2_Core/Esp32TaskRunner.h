#ifndef KINOPIO_L2_CORE_ESP32TASKRUNNER_H
#define KINOPIO_L2_CORE_ESP32TASKRUNNER_H

#if defined(ESP32) && __has_include(<freertos/FreeRTOS.h>) && __has_include(<freertos/task.h>)
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

class Esp32TaskRunner {
 public:
  typedef void (*StepFn)(void* userData);

#if defined(ESP32) && __has_include(<freertos/FreeRTOS.h>) && __has_include(<freertos/task.h>)
  bool begin(const char* name, uint32_t stackWords, UBaseType_t priority, BaseType_t core, StepFn step, void* userData);
  void stop();
  bool running() const { return _running; }
  bool stopRequested() const { return _stopRequested; }

 private:
  static void taskMain(void* context);

  TaskHandle_t _taskHandle = nullptr;
  StepFn _step = nullptr;
  void* _userData = nullptr;
  volatile bool _running = false;
  volatile bool _stopRequested = false;
#else
  bool begin(const char*, uint32_t, unsigned int, int, StepFn, void*) { return false; }
  void stop() {}
  bool running() const { return false; }
  bool stopRequested() const { return false; }
#endif
};

#endif
