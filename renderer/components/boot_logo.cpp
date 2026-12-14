// Boot logo: the full Facet logo (the mark + the word) the panel draws the moment its display is up, before the
// runtime loads anything (firmware/fw_device.h boot_show, #245). The repo's logo artwork (.github/assets/facet-logo-*.svg,
// a 182 x 64 box) drawn with the Pen, no picture: the mark = a rounded square outline (fg:text) over a surface fill,
// the accent dot top left, a text bar and a dim short bar; the word = "Facet" in type:wordmark (Inter semibold, the
// artwork's face). The word's drawn width sets the scale (one artwork unit = its width / 94.1), so the mark always
// matches the word at either density. Under it, small and dim, the firmware version (prop version: the panel passes
// its own; empty = none). Centred in its box (the largest centred square). No taps, no update: the first screen
// replaces it.
#include "fw.h"
#include "fx.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace {
std::string version;  // the version line, kept for the Pen's redraws: one boot logo at a time (so one variant: a
                     // second one built after it would change the first one's line)
// the artwork's own numbers: the word spans x 82.8 .. 176.9 (94.1 wide), its capitals y 17.4 .. 45 (middle 31.2);
// the whole logo x 2.5 .. 176.9 (middle 89.7), y 2.5 .. 61.5 (middle 32)
constexpr float WORD_W = 94.1f, WORD_X = 129.9f, WORD_Y = 31.2f, MID_X = 89.7f, MID_Y = 32.0f;
void draw(const fx::Pen &p) {
  const float u = p.text_w("Facet", "type:wordmark") / WORD_W;  // px per artwork unit
  auto x = [&](float v) { return (int) std::lround((v - MID_X) * u); };
  auto y = [&](float v) { return (int) std::lround((v - MID_Y) * u); };
  auto len = [&](float v) { return (int) std::lround(v * u); };
  p.rect(x(4), y(4), len(56), len(56), "bg:surface", len(14));
  p.rect(x(4), y(4), len(56), len(56), "fg:text", len(14), std::max(1, len(3)));
  p.disc(x(18.5f), y(18.5f), len(3.5f), "fg:accent");
  p.rect(x(15), y(29), len(34), len(10), "fg:text", len(3));
  p.rect(x(15), y(43), len(20), len(4), "fg:text-dim", len(2));
  p.text(x(WORD_X), y(WORD_Y), "Facet", "type:wordmark", "fg:text");
  if (!version.empty()) p.text(0, y(61.5f) + fx::type_box("type:label") * 2, version.c_str(), "type:label", "fg:text-dim");
}
}  // namespace

FW_COMPONENT(boot_logo, "Boot logo", "components", R"({
  "about": "The Facet logo the panel shows while it starts, until the first screen is ready.",
  "contract": 2,
  "parts": [],
  "frame": [320, 320],
  "props": [
    {"name": "version", "about": "The firmware version shown small under the logo. Empty hides it.", "type": "text", "default": "0.6.1"}
  ],
  "variants": [
    {"label": "logo", "props": {"version": "0.6.1"}}
  ]
})") {
  version = p["version"] | "";
  fx::drawn(parent, draw, "centre");
}
