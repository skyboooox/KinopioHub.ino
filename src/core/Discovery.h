#pragma once
#include "../KinopioHub.h"
#include <WiFiUdp.h>
namespace kinopio {
class Discovery {
  Config config_;
  WiFiUDP udp_;
  std::string domain_, key_;
  std::map<std::string, uint32_t> probes_;
  bool started_ = false;

public:
  explicit Discovery(const Config &);
  ~Discovery();
  std::string poll(bool connected);
};
} // namespace kinopio
