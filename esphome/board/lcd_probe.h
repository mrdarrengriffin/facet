// Waveshare ESP32-P4-86 / ESP32-P4-WIFI6-Touch-LCD-4B: which 720x720 screen is fitted (#237). Waveshare fits either an
// ST7703 or a JD9365DA to the same board; ESPHome's mipi_dsi takes one start-up sequence at build time, so before the
// display sets up (on_boot priority 800: after esp_ldo powers the D-PHY, before mipi_dsi) a short-lived DSI bus reads
// the panel ID and, on a JD9365DA, hands the display that panel's sequence and timing. Unknown or no answer = ST7703,
// the board's default (WAVESHARE-P4-86-PANEL), so a failed probe changes nothing.
//
// The probe (bounded DCS read, ST7703 ID 38 21 1F, JD9365 unlock + page-1 ID 93 65), the JD9365DA (8904ANT 720x720)
// start-up commands and its timing are from Waveshare's waveshare/waveshare_boards 0.3.8,
// boards/esp32_p4_wifi6_touch_lcd_4b (lcd_panel_probe.c, jd9365_720_720_init.h, setup_device.c):
//   SPDX-FileCopyrightText: 2024-2026 Espressif Systems (Shanghai) CO LTD; 2026 Waveshare
//   SPDX-License-Identifier: Apache-2.0
// The command list below is ESPHome's encoding of it (cmd, arg count, args; n, 0xFF = delay n ms), as ESPHome
// 2026.9.1 builds it for a CUSTOM mipi_dsi model with color_order RGB: Waveshare's list without sleep out / display
// on, then COLMOD, MADCTL, INVOFF, sleep out, display on.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include "driver/gpio.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_io_interface.h"
#include "esphome/core/log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/mipi_dsi_ll.h"
#include "esphome/components/mipi_dsi/mipi_dsi.h"

namespace panel {
namespace lcdprobe {

enum class Kind : uint8_t { unknown, st7703, jd9365 };
inline Kind &kind() { static Kind k = Kind::unknown; return k; }
// "ST7703", "JD9365DA", or "ST7703 (not detected)" when the panel gave no ID and the default was kept
inline const char *name() {
  switch (kind()) {
    case Kind::jd9365: return "JD9365DA";
    case Kind::st7703: return "ST7703";
    default: return "ST7703 (not detected)";
  }
}

static constexpr const char *TAG = "lcd_probe";
static constexpr int RESET_GPIO = 27;
static constexpr int64_t TIMEOUT_US = 100000;

inline esp_err_t send_header_(dsi_host_dev_t *host, mipi_dsi_data_type_t type, uint8_t high, uint8_t low, int64_t deadline) {
  while (mipi_dsi_host_ll_gen_is_cmd_fifo_full(host)) {
    if (esp_timer_get_time() >= deadline) return ESP_ERR_TIMEOUT;
    vTaskDelay(1);
  }
  mipi_dsi_host_ll_gen_set_packet_header(host, 0, type, high, low);
  return ESP_OK;
}

// IDF's DBI rx_param waits without a bound when the panel never answers: this one gives up after 100 ms
inline esp_err_t bounded_rx_param_(esp_lcd_panel_io_t *io, int command, void *param, size_t size) {
  if (io == nullptr || param == nullptr || size == 0 || size > UINT16_MAX || command < 0 || command > UINT8_MAX)
    return ESP_ERR_INVALID_ARG;
  dsi_host_dev_t *host = MIPI_DSI_LL_GET_HOST(0);
  const int64_t deadline = esp_timer_get_time() + TIMEOUT_US;
  memset(param, 0, size);
  while (!mipi_dsi_host_ll_gen_is_read_fifo_empty(host)) {
    (void) mipi_dsi_host_ll_gen_read_payload_fifo(host);
    if (esp_timer_get_time() >= deadline) return ESP_ERR_TIMEOUT;
  }
  esp_err_t ret = send_header_(host, MIPI_DSI_DT_SET_MAXIMUM_RETURN_PKT, (size >> 8) & 0xff, size & 0xff, deadline);
  if (ret != ESP_OK) return ret;
  mipi_dsi_host_ll_enable_video_mode(host, false);
  mipi_dsi_host_ll_enable_bta(host, true);
  mipi_dsi_host_ll_gen_set_rx_vcid(host, 0);
  ret = send_header_(host, MIPI_DSI_DT_DCS_READ_0, 0, command, deadline);
  if (ret == ESP_OK) {
    while (mipi_dsi_host_ll_gen_is_read_cmd_busy(host) || mipi_dsi_host_ll_gen_is_read_fifo_empty(host)) {
      if (esp_timer_get_time() >= deadline) { ret = ESP_ERR_TIMEOUT; break; }
      vTaskDelay(1);
    }
  }
  if (ret == ESP_OK) {
    size_t copied = 0;
    while (!mipi_dsi_host_ll_gen_is_read_fifo_empty(host)) {
      uint32_t word = mipi_dsi_host_ll_gen_read_payload_fifo(host);
      for (int i = 0; i < 4 && copied < size; ++i) ((uint8_t *) param)[copied++] = (word >> (i * 8)) & 0xff;
      if (esp_timer_get_time() >= deadline) { ret = ESP_ERR_TIMEOUT; break; }
    }
    if (ret == ESP_OK && copied != size) ret = ESP_ERR_INVALID_RESPONSE;
  }
  mipi_dsi_host_ll_enable_bta(host, false);
  return ret;
}

inline Kind probe_(esp_lcd_panel_io_handle_t io) {
  io->rx_param = bounded_rx_param_;
  uint8_t id[3] = {0};
  esp_err_t ret = esp_lcd_panel_io_rx_param(io, 0x04, id, sizeof(id));
  ESP_LOGI(TAG, "DCS display ID: %02X %02X %02X (%s)", id[0], id[1], id[2], esp_err_to_name(ret));
  if (ret != ESP_OK) return Kind::unknown;  // the command engine is in an unknown state: no page writes after it
  if (id[0] == 0x38 && id[1] == 0x21 && id[2] == 0x1f) return Kind::st7703;
  static const uint8_t unlock[][2] = {{0xe0, 0x00}, {0xe1, 0x93}, {0xe2, 0x65}, {0xe3, 0xf8}, {0xe0, 0x01}};
  for (auto &u : unlock)
    if (send_header_(MIPI_DSI_LL_GET_HOST(0), MIPI_DSI_DT_DCS_SHORT_WRITE_1, u[1], u[0],
                     esp_timer_get_time() + TIMEOUT_US) != ESP_OK)
      return Kind::unknown;
  uint8_t jd[2] = {0};
  ret = esp_lcd_panel_io_rx_param(io, 0x8d, &jd[0], 1);
  if (ret == ESP_OK) ret = esp_lcd_panel_io_rx_param(io, 0x8e, &jd[1], 1);
  ESP_LOGI(TAG, "JD9365 page 1 ID: %02X %02X (%s)", jd[0], jd[1], esp_err_to_name(ret));
  return ret == ESP_OK && jd[0] == 0x93 && jd[1] == 0x65 ? Kind::jd9365 : Kind::unknown;
}

inline const std::vector<uint8_t> &jd9365_sequence() {
  static const std::vector<uint8_t> seq = {
      0xE0, 1, 0x00,
      0xE1, 1, 0x93,
      0xE2, 1, 0x65,
      0xE3, 1, 0xF8,
      0x80, 1, 0x01,
      0xE0, 1, 0x01,
      0x00, 1, 0x00,
      0x01, 1, 0x85,
      0x03, 1, 0x00,
      0x04, 1, 0x73,
      0x17, 1, 0x00,
      0x18, 1, 0xBF,
      0x19, 1, 0x00,
      0x1A, 1, 0x00,
      0x1B, 1, 0xBF,
      0x1C, 1, 0x00,
      0x1F, 1, 0x7E,
      0x20, 1, 0x24,
      0x21, 1, 0x24,
      0x22, 1, 0x4E,
      0x24, 1, 0xFE,
      0x37, 1, 0x09,
      0x38, 1, 0x04,
      0x3C, 1, 0x76,
      0x3D, 1, 0xFF,
      0x3E, 1, 0xFF,
      0x3F, 1, 0x7F,
      0x40, 1, 0x04,
      0x41, 1, 0x5A,
      0x44, 1, 0x11,
      0x55, 1, 0x02,
      0x56, 1, 0x01,
      0x57, 1, 0x69,
      0x58, 1, 0x09,
      0x59, 1, 0xEA,
      0x5A, 1, 0x1E,
      0x5B, 1, 0x1E,
      0x5D, 1, 0x78,
      0x5E, 1, 0x64,
      0x5F, 1, 0x54,
      0x60, 1, 0x48,
      0x61, 1, 0x43,
      0x62, 1, 0x35,
      0x63, 1, 0x3A,
      0x64, 1, 0x24,
      0x65, 1, 0x3D,
      0x66, 1, 0x3C,
      0x67, 1, 0x3C,
      0x68, 1, 0x5C,
      0x69, 1, 0x4D,
      0x6A, 1, 0x56,
      0x6B, 1, 0x49,
      0x6C, 1, 0x45,
      0x6D, 1, 0x37,
      0x6E, 1, 0x25,
      0x6F, 1, 0x0F,
      0x70, 1, 0x78,
      0x71, 1, 0x64,
      0x72, 1, 0x54,
      0x73, 1, 0x48,
      0x74, 1, 0x43,
      0x75, 1, 0x35,
      0x76, 1, 0x3A,
      0x77, 1, 0x24,
      0x78, 1, 0x3D,
      0x79, 1, 0x3C,
      0x7A, 1, 0x3C,
      0x7B, 1, 0x5C,
      0x7C, 1, 0x4D,
      0x7D, 1, 0x56,
      0x7E, 1, 0x49,
      0x7F, 1, 0x45,
      0x80, 1, 0x37,
      0x81, 1, 0x25,
      0x82, 1, 0x0F,
      0xE0, 1, 0x02,
      0x00, 1, 0x35,
      0x01, 1, 0x5F,
      0x02, 1, 0x40,
      0x03, 1, 0x42,
      0x04, 1, 0x5F,
      0x05, 1, 0x17,
      0x06, 1, 0x18,
      0x07, 1, 0x5E,
      0x08, 1, 0x48,
      0x09, 1, 0x4A,
      0x0A, 1, 0x44,
      0x0B, 1, 0x46,
      0x0C, 1, 0x5F,
      0x0D, 1, 0x5F,
      0x0E, 1, 0x5F,
      0x0F, 1, 0x5F,
      0x10, 1, 0x5F,
      0x12, 1, 0x5F,
      0x13, 1, 0x5F,
      0x14, 1, 0x5F,
      0x15, 1, 0x5F,
      0x16, 1, 0x35,
      0x17, 1, 0x5F,
      0x18, 1, 0x41,
      0x19, 1, 0x43,
      0x1A, 1, 0x5F,
      0x1B, 1, 0x17,
      0x1C, 1, 0x18,
      0x1D, 1, 0x5E,
      0x1E, 1, 0x49,
      0x1F, 1, 0x4B,
      0x20, 1, 0x45,
      0x21, 1, 0x47,
      0x22, 1, 0x5F,
      0x23, 1, 0x5F,
      0x24, 1, 0x5F,
      0x25, 1, 0x5F,
      0x26, 1, 0x5F,
      0x27, 1, 0x5F,
      0x28, 1, 0x5F,
      0x2A, 1, 0x5F,
      0x2B, 1, 0x5F,
      0x2C, 1, 0x35,
      0x2D, 1, 0x5E,
      0x2E, 1, 0x43,
      0x2F, 1, 0x41,
      0x30, 1, 0x5F,
      0x31, 1, 0x17,
      0x32, 1, 0x18,
      0x33, 1, 0x5F,
      0x34, 1, 0x47,
      0x35, 1, 0x45,
      0x36, 1, 0x4B,
      0x37, 1, 0x49,
      0x38, 1, 0x5F,
      0x39, 1, 0x5F,
      0x3A, 1, 0x5F,
      0x3B, 1, 0x5F,
      0x3C, 1, 0x5F,
      0x3D, 1, 0x5F,
      0x3E, 1, 0x5F,
      0x3F, 1, 0x5F,
      0x40, 1, 0x5F,
      0x41, 1, 0x5F,
      0x42, 1, 0x35,
      0x43, 1, 0x5E,
      0x44, 1, 0x42,
      0x45, 1, 0x40,
      0x46, 1, 0x5F,
      0x47, 1, 0x17,
      0x48, 1, 0x18,
      0x49, 1, 0x5F,
      0x4A, 1, 0x46,
      0x4B, 1, 0x44,
      0x4C, 1, 0x4A,
      0x4D, 1, 0x48,
      0x4E, 1, 0x5F,
      0x4F, 1, 0x5F,
      0x50, 1, 0x5F,
      0x51, 1, 0x5F,
      0x52, 1, 0x5F,
      0x53, 1, 0x5F,
      0x54, 1, 0x5F,
      0x55, 1, 0x5F,
      0x56, 1, 0x5F,
      0x57, 1, 0x5F,
      0x58, 1, 0x40,
      0x59, 1, 0x00,
      0x5A, 1, 0x00,
      0x5B, 1, 0x30,
      0x5C, 1, 0x07,
      0x5D, 1, 0x30,
      0x5E, 1, 0x01,
      0x5F, 1, 0x02,
      0x60, 1, 0x40,
      0x61, 1, 0x01,
      0x62, 1, 0x02,
      0x63, 1, 0x06,
      0x64, 1, 0x68,
      0x65, 1, 0x42,
      0x66, 1, 0xE5,
      0x67, 1, 0x73,
      0x68, 1, 0x0B,
      0x69, 1, 0x06,
      0x6A, 1, 0x68,
      0x6B, 1, 0x08,
      0x6C, 1, 0x00,
      0x6D, 1, 0x08,
      0x6E, 1, 0x08,
      0x6F, 1, 0x08,
      0x70, 1, 0x00,
      0x71, 1, 0x00,
      0x72, 1, 0x06,
      0x73, 1, 0x68,
      0x74, 1, 0x00,
      0x75, 1, 0xF8,
      0x76, 1, 0x00,
      0x77, 1, 0xAA,
      0x78, 1, 0xDF,
      0x79, 1, 0xE1,
      0x7A, 1, 0x06,
      0x7B, 1, 0x00,
      0x7C, 1, 0x00,
      0x7D, 1, 0x03,
      0x7E, 1, 0x7B,
      0x81, 1, 0x20,
      0x83, 1, 0xD6,
      0xE0, 1, 0x00,
      0xE6, 1, 0x02,
      0xE7, 1, 0x02,
      0x3A, 1, 0x55,
      0x36, 1, 0x00,
      0x20, 0,
      0, 0xFF,  // delay 0 ms
      0x11, 0,
      10, 0xFF,  // delay 10 ms
      0x29, 0,
      10, 0xFF,  // delay 10 ms
  };
  return seq;
}

// Probe the panel, then set up `lcd` for what answered. Runs once, before mipi_dsi's setup().
inline void select(esphome::mipi_dsi::MipiDsi *lcd) {
  esp_lcd_dsi_bus_handle_t bus = nullptr;
  esp_lcd_panel_io_handle_t io = nullptr;
  esp_lcd_dsi_bus_config_t bus_config = {};
  bus_config.bus_id = 0;
  bus_config.num_data_lanes = 2;
  bus_config.lane_bit_rate_mbps = 480;
  esp_lcd_dbi_io_config_t dbi_config = {};
  dbi_config.virtual_channel = 0;
  dbi_config.lcd_cmd_bits = 8;
  dbi_config.lcd_param_bits = 8;
  if (esp_lcd_new_dsi_bus(&bus_config, &bus) == ESP_OK && esp_lcd_new_panel_io_dbi(bus, &dbi_config, &io) == ESP_OK) {
    gpio_config_t rst = {};
    rst.pin_bit_mask = 1ULL << RESET_GPIO;
    rst.mode = GPIO_MODE_OUTPUT;
    gpio_config(&rst);
    gpio_set_level((gpio_num_t) RESET_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level((gpio_num_t) RESET_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level((gpio_num_t) RESET_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
    kind() = probe_(io);
  } else {
    ESP_LOGW(TAG, "no DSI bus for the probe");
  }
  if (io != nullptr) esp_lcd_panel_io_del(io);
  if (bus != nullptr) esp_lcd_del_dsi_bus(bus);
  ESP_LOGW(TAG, "Screen: %s", name());
  if (kind() != Kind::jd9365) return;
  lcd->set_init_sequence(jd9365_sequence());
  lcd->set_pclk_frequency(240.0f / 7.0f);
  lcd->set_hsync_back_porch(30);
  lcd->set_hsync_pulse_width(24);
  lcd->set_hsync_front_porch(30);
  lcd->set_vsync_back_porch(16);
  lcd->set_vsync_pulse_width(2);
  lcd->set_vsync_front_porch(12);
}

}  // namespace lcdprobe
}  // namespace panel
