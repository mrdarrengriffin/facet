# ESPHome external component `facet_wb` (firmware/bundle.mjs copies this as __init__.py next to the bundled sources):
# the Facet WASM workbench core + foundations + components on a real panel. YAML:
#   facet_wb:
#     board: guition-4848s040   # the board id (boards/<id>.json)
#     width: 480             # screen size in device px
#     height: 480
#     density: 1x            # 1x | 1.5x: the renderer build (1x defines FW_1X for every file)
#     probation: 3min        # optional, = safe_mode boot_is_good_after (on-screen countdown after an OTA)
# Needs lvgl (one display) and web_server (port 80): GET /fw/info, GET /fw/meta, POST /fw/show (firmware/fw_device.h).
import esphome.codegen as cg
import esphome.config_validation as cv

from esphome.core import CORE

# host platform (virtual panel, #235): no web server (web_server_base is IDF/Arduino only)
DEPENDENCIES = ["lvgl"] if CORE.is_host else ["lvgl", "web_server_base"]
AUTO_LOAD = ["json"]
CODEOWNERS = []

CONFIG_SCHEMA = cv.Schema(
    {
        cv.Required("board"): cv.string,
        cv.Required("width"): cv.int_range(min=64, max=2048),
        cv.Required("height"): cv.int_range(min=64, max=2048),
        cv.Optional("density", default="1.5x"): cv.one_of("1x", "1.5x"),
        # deck pages kept built (core/device.cpp kept pages; boards/<id>.json memory.keep_pages; 0 = every page built on tap)
        cv.Optional("keep_pages", default=0): cv.int_range(min=0, max=16),
        # ... kept only while this much PSRAM stays free (KB; boards/<id>.json memory.keep_floor_kb; 0 = no floor)
        cv.Optional("keep_floor_kb", default=0): cv.int_range(min=0, max=65536),
        # = safe_mode boot_is_good_after: how long the "Update settling" chip counts down after an OTA
        cv.Optional("probation", default="180s"): cv.positive_time_period_seconds,
    }
)


async def to_code(config):
    # the panel's own Home Assistant link (fw_device.h halink): GETs on esp_http_client, Energy's reads on
    # esp_transport_ws; ESPHome leaves both out of a build unless a component asks for them
    if CORE.is_host:
        cg.add_define("FW_HOST")
    else:
        from esphome.components.esp32 import include_builtin_idf_component

        include_builtin_idf_component("esp_http_client")
        include_builtin_idf_component("tcp_transport")
    cg.add_global(cg.RawStatement('#include "esphome/components/facet_wb/fw_device.h"'))
    cg.add_define("FW_DEVICE_BOARD", config["board"])
    cg.add_define("FW_DEVICE_W", config["width"])
    cg.add_define("FW_DEVICE_H", config["height"])
    if config["density"] == "1x":
        cg.add_build_flag("-DFW_1X")
    cg.add_define("FW_PROBATION_S", config["probation"].total_seconds)
    cg.add_define("FW_KEEP_PAGES", config["keep_pages"])
    cg.add_define("FW_KEEP_FLOOR_KB", config["keep_floor_kb"])
