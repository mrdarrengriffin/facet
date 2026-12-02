// #235 host stand-in: no Wi-Fi component on the host (the network is the machine's)
#pragma once
#include <cstdint>
namespace esphome::wifi {
class WiFiComponent {
 public:
  bool is_connected() { return true; }
  int8_t wifi_rssi() { return -40; }
};
inline WiFiComponent *global_wifi_component = nullptr;
}  // namespace esphome::wifi
