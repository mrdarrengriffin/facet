// Home Assistant data for screens (one-renderer plan §2.3, first slice): the same code on the panels and in
// the WASM workbench. Header-only (core/*.h is bundled as is).
//   store    the latest value per (entity, attribute) ("" = the state), the only place HA data lands. Hosts put():
//            the panel from its HA API subscriptions (firmware/fw_device.h), the workbench from its host
//            (polled; core/main.cpp fw_ha_put).
//   wants    the (entity, attribute) pairs bound by anything built (or declared up front: want()). The panel subscribes
//            to each new pair once (on_want; HA can't unsubscribe), the workbench polls fw_ha_wants().
//   binds    a component prop may be {"e": "light.x", "a"?: "brightness", "fmt"?: ...} instead of a value; bound()
//            builds the component with the values from the store and, when one of its pairs changes, moves it through
//            its update path (FW_UPDATE, silent), never a rebuild. fmt: (none) the raw string; "on" state == on (bool);
//            "playing" state == playing (bool: a media player's play / pause);
//            "pct" a 0-255 attribute as 0-100 (missing / None = 0); "avail" "unavailable" when the state is
//            unavailable / unknown, "missing" when the host reported an empty state (HA has no such entity: the
//            host puts "" for it), else "default" (no value yet = "default"); "dim" whether a light can be dimmed
//            (false for switch.* and a light whose supported_color_modes is only onoff; missing = true); "light" the light row's sub text
//            ("Off", "On", "On · 64%"); "name" the friendly_name (else the entity id); "num" a number attribute
//            (a thermostat's temperature / current_temperature; missing = the component's default); "frac" a 0-1
//            attribute as 0-100 (a media player's volume_level; missing = the component's default); "art" a picture
//            attribute (a media player's entity_picture) as an image address: None / missing = "", a path on Home
//            Assistant gets the panel's HA address in front (in the workbench it stays a path its host fetches).
//   hold     instant feedback (simple model): a control the person just moved shows the new value at once (its own
//            animation); hold(obj, ms, e, a, expect) keeps store updates off it until HA reports `expect` for (e, a)
//            (confirmed: settle on the store) or ms pass (timed out / refused: back to what HA says). Pending text is
//            the screen's (the room's "Turning on").
//   actions  act(obj, service, entity, data_json) = a closed whitelist (light.turn_on [+ brightness_pct 0-100],
//            light.turn_off, light.toggle on light.* entities; climate.set_temperature {temperature},
//            climate.set_hvac_mode {hvac_mode: off|heat|cool|heat_cool|auto|dry|fan_only}, climate.set_preset_mode
//            {preset_mode} on climate.* entities; media_player.media_play_pause / media_next_track /
//            media_previous_track, media_player.volume_set {volume_level 0..1}, media_player.select_source {source} on
//            media_player.* entities;
//            cover.open_cover / close_cover / stop_cover, set_cover_position {position}, set_cover_tilt_position
//            {tilt_position} 0-100 on cover.* entities): emits
//            "ha" {service, entity, data} (the workbench host calls HA) and calls the action sink (the panel: an HA action over its API).
// TODO (full "wish" model, plan §2.3): wishes per entity shared across screens, drag throttling (brightness while
// dragging), providers, a deck-wide subscription union, big attributes kept raw.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "fw.h"
#include "colour_values_gen.h"  // tokens::comp (ha_unconfirmed)
namespace fw::dev::ha_link { const std::string &url(); }  // the panel's HA address (core/device.h; "" in the workbench)

namespace fw {
namespace ha {
using Pair = std::pair<std::string, std::string>;  // (entity, attribute "" = state)
using WantSink = void (*)(const std::string &e, const std::string &a);
using ActSink = void (*)(const char *service, const char *entity, const char *data_json);
// asks (CONTRACT.md C51 adapters): an HA action whose REPLY a feed's adapter reads (calendar.get_events:
// the Bins feed). Closed list (ask()); the host sends it (the panel: an HA action with wants_response over its API;
// the workbench: its host) and hands the reply's JSON back with answer(id, ok, json).
using AskSink = void (*)(uint32_t id, const char *service, const char *data_json);
using AskDone = void (*)(void *ctx, bool ok, const std::string &json);

struct Bound {
  lv_obj_t *obj = nullptr;
  const Component *c = nullptr;
  std::string spec;  // the props as given (with binds), JSON
  std::vector<Pair> pairs;
  uint32_t hold_until = 0;  // lv_tick; 0 = not held
  Pair expect_pair;
  std::string expect;
  bool expect_pct = false;  // expect = a 0-100 value of a 0-255 attribute (brightness)
  bool dirty = false;
  bool dim = false;          // shown dimmed: it reads a value not confirmed since Home Assistant reconnected
  lv_opa_t opa_before = LV_OPA_COVER;
};
struct State {
  std::map<Pair, std::string> store;
  std::vector<Pair> wants;
  std::vector<Bound *> bounds;
  WantSink want_sink = nullptr;
  ActSink act_sink = nullptr;
  std::vector<void (*)(const std::string &e, const std::string &a, const std::string &v)> put_hooks;  // on_put
  lv_timer_t *timer = nullptr;
  std::vector<std::pair<std::string, void (*)()>> locals;  // on_local: entity -> its source's fresh()
  AskSink ask_sink = nullptr;
  uint32_t next_ask = 1;
  std::map<uint32_t, std::pair<AskDone, void *>> asks;  // waiting for their answer
  std::map<std::string, std::string> feeds;  // feed entity -> its settings (JSON: the spec's "feeds", params filled in)
  // local sources already asked for their values since the last tick: a screen's binds read the same feed
  // dozens of times while it builds; one fresh() each is enough (Moon: 30 binds x its 75-day table = 4 s, a watchdog reset)
  std::vector<std::string> freshed;
  // a missing entity (facet-260): Home Assistant sends nothing for an entity it does not have, so a state still
  // unanswered MISSING_MS after it was wanted while the host was connected is put as "" (the host's word for "no such
  // entity": the screens' missing / unavailable state). set_connected: the panel's API link (the workbench and tests: off)
  // told: the host says whether it is connected at all (a panel; the workbench and most tests never do). Told and not
  // connected = Home Assistant itself is not reached: the feeds say Offline over the values from before (offline())
  bool connected = false, told = false;
  // mirror (the editor a panel serves, fw_ha_mirror): the local sources' values (panel.*: the feeds, the timers) come
  // from the panel like Home Assistant's, never made here: want() passes them on, their own rounds and fresh() do nothing
  bool mirror = false;
  uint32_t connected_at = 0;
  std::map<std::string, uint32_t> wanted_at;  // entity -> when its state was first wanted
  // after Home Assistant reconnects, every value it sent before is unconfirmed until it sends it again (it does on
  // subscribe); a part reading one still unconfirmed UNCONFIRMED_MS after the reconnect shows dimmed (#138)
  std::set<Pair> unconfirmed;
};
constexpr uint32_t MISSING_MS = 10000, UNCONFIRMED_MS = 10000;
inline State &S() {
  static State s;
  return s;
}

inline const std::string *get(const std::string &e, const std::string &a = "") {
  auto it = S().store.find({e, a});
  return it == S().store.end() ? nullptr : &it->second;
}
// local sources: an entity the panel fills itself, never Home Assistant (the timers: "panel.timer",
// core/device.h). want() never passes it to a host (no subscription, not in wants()); a bind that reads it first asks
// the source to put its current values (fresh(): a screen built now never shows a stale second)
inline void (*local(const std::string &e))() {
  for (auto &l : S().locals)
    if (l.first == e) return l.second;
  return nullptr;
}
inline void on_local(const char *entity, void (*fresh)()) {
  if (!local(entity)) S().locals.push_back({entity, fresh});
}
inline void want(const std::string &e, const std::string &a = "") {
  if (e.empty() || (local(e) && !S().mirror)) return;
  State &s = S();
  if (std::find(s.wants.begin(), s.wants.end(), Pair{e, a}) != s.wants.end()) return;
  s.wants.push_back({e, a});
  if (a.empty()) s.wanted_at.emplace(e, lv_tick_get());
  if (s.want_sink) s.want_sink(e, a);
}
inline void set_connected(bool on) {
  State &s = S();
  if (on && !s.connected) {
    s.connected_at = lv_tick_get();
    s.unconfirmed.clear();
    for (const auto &kv : s.store)  // Home Assistant's values only: not the panel's own (local) or pseudo entities
      if (!local(kv.first.first) && kv.first.first.compare(0, 6, "facet.")) s.unconfirmed.insert(kv.first);
  }
  s.connected = on, s.told = true;
}
inline bool offline() { return S().told && !S().connected; }
// connected at least MISSING_MS: long enough for an answer HA never gives to mean "it has none"
inline bool settled() { return S().connected && lv_tick_diff(lv_tick_get(), S().connected_at) >= MISSING_MS; }
inline void on_want(WantSink f) {  // the panel: subscribe; called at once for every pair wanted so far
  S().want_sink = f;
  for (const Pair &p : std::vector<Pair>(S().wants)) f(p.first, p.second);
}
inline void on_act(ActSink f) { S().act_sink = f; }
// a runtime that reacts to a pair without a component (the device's toasts: "facet.toast"); called on every change
inline void on_put(void (*f)(const std::string &e, const std::string &a, const std::string &v)) { S().put_hooks.push_back(f); }
inline const std::vector<Pair> &wants() { return S().wants; }

// ---- binds
inline bool is_bind(ArduinoJson::JsonVariantConst v) { return v.is<ArduinoJson::JsonObjectConst>() && v["e"].is<const char *>(); }
inline double num(const std::string *v) {
  if (!v || v->empty()) return NAN;
  char *end = nullptr;
  const double x = strtod(v->c_str(), &end);
  return end == v->c_str() ? NAN : x;
}
inline int pct(const std::string &e, const char *a) {
  const double b = num(get(e, a));
  return std::isfinite(b) ? (int) std::lround(LV_CLAMP(0.0, b, 255.0) * 100 / 255) : 0;
}
// fmt time / day: an ISO time ("2026-10-24T09:03:12+01:00", HA's) -> "09:03" today / "Mon 22:05"
// (time), "today 07:59" / "yesterday 18:42" / "Mon 18:42" (day); local time; "" when it doesn't parse
inline std::string when(const std::string &iso, bool day, time_t now = time(nullptr)) {
  int Y, M, D, h, m;
  double sec = 0;
  if (sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%lf", &Y, &M, &D, &h, &m, &sec) < 5 || M < 1 || M > 12) return "";
  // days from the civil date (UTC), then the offset after the seconds (Z, +hh:mm, -hh:mm)
  const int y = Y - (M <= 2), era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400, mp = (M + 9) % 12;
  const long days = era * 146097L + yoe * 365L + yoe / 4 - yoe / 100 + (153 * mp + 2) / 5 + D - 1 - 719468L;
  long t = days * 86400L + h * 3600L + m * 60L + (long) sec;
  const size_t tp = iso.find('T');
  const size_t z = iso.find_first_of("+-Z", tp == std::string::npos ? 0 : tp);
  if (z != std::string::npos && iso[z] != 'Z') { int oh = 0, om = 0; sscanf(iso.c_str() + z + 1, "%d:%d", &oh, &om); t -= (iso[z] == '-' ? -1 : 1) * (oh * 3600L + om * 60L); }
  const time_t tt = (time_t) t;
  struct tm a, b;
  localtime_r(&tt, &a);
  localtime_r(&now, &b);
  static const char *const WD[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  char hm[8];
  snprintf(hm, sizeof hm, "%02d:%02d", a.tm_hour, a.tm_min);
  const long da = (long) (tt - a.tm_hour * 3600 - a.tm_min * 60 - a.tm_sec) / 86400, db = (long) (now - b.tm_hour * 3600 - b.tm_min * 60 - b.tm_sec) / 86400;
  const long ago = now < 1600000000 ? 99 : db - da;  // no clock yet: the weekday form
  if (!day) return ago == 0 ? std::string(hm) : std::string(WD[a.tm_wday]) + " " + hm;
  return std::string(ago == 0 ? "today" : ago == 1 ? "yesterday" : WD[a.tm_wday]) + " " + hm;
}
// the value of one bind into out[key]; the pairs it reads go to `pairs`
inline void bind_raw(ArduinoJson::JsonVariantConst b, ArduinoJson::JsonObject out, const char *key, std::vector<Pair> *pairs);
// s (the value while the entity is empty: the factory demo), map / else (the value as words or a tone), tpl ("{}")
inline void bind_value(ArduinoJson::JsonVariantConst b, ArduinoJson::JsonObject out, const char *key, std::vector<Pair> *pairs) {
  const std::string e = b["e"] | "";
  const bool sample = e.empty() && b["s"].is<const char *>();
  if (sample) {
    const std::string fmt = b["fmt"] | "";
    const char *sv = b["s"];
    if (fmt == "num" || fmt == "frac" || fmt == "pct") { char *end = nullptr; const double x = strtod(sv, &end); if (end != sv) out[key] = x; }
    else if (fmt == "time" || fmt == "day") { const std::string w = strchr(sv, 'T') ? when(sv, fmt == "day") : std::string(sv); out[key] = w; }
    else if (fmt == "on") out[key] = !strcmp(sv, "on");
    else if (fmt == "playing") out[key] = !strcmp(sv, "playing");
    else out[key] = sv;
  } else bind_raw(b, out, key, pairs);
  std::string one;  // fmt count: the number of items; the one item's name (before its colon) when there is one
  if ((b["fmt"] | "") == std::string("count")) {
    const std::string l = out[key] | "";
    int n = 0;
    for (size_t i = 0; i < l.size();) {
      size_t j = l.find(',', i);
      if (j == std::string::npos) j = l.size();
      std::string it = l.substr(i, j - i);
      while (!it.empty() && it.front() == ' ') it.erase(0, 1);
      if (!it.empty()) { n++; one = it.substr(0, it.rfind(':')); }
      i = j + 1;
    }
    if (n != 1) one.clear();
    out[key] = std::to_string(n);
  }
  if (b["map"].isNull() && b["tpl"].isNull()) return;
  std::string v;
  ArduinoJson::JsonVariant cur = out[key];
  if (cur.is<double>()) { char nb[24]; snprintf(nb, sizeof nb, "%g", cur.as<double>()); v = nb; }
  else if (cur.is<bool>()) v = cur.as<bool>() ? "on" : "off";
  else v = cur | "";
  if (b["map"].is<ArduinoJson::JsonObjectConst>()) {
    ArduinoJson::JsonVariantConst m = b["map"][v.c_str()];
    const std::string was = v;
    if (m.is<const char *>()) v = m.as<const char *>();
    else if (b["else"].is<const char *>()) v = b["else"].as<const char *>();
    const size_t at = v.find("{}");  // "{}" in a map / else value: the one item (count), else the value itself
    if (at != std::string::npos && v != was) v.replace(at, 2, m.is<const char *>() && !one.empty() ? one : was);
  }
  if (b["tpl"].is<const char *>() && !v.empty()) {
    std::string t = b["tpl"].as<const char *>();
    const size_t at = t.find("{}");
    if (at != std::string::npos) t.replace(at, 2, v);
    v = t;
  }
  out[key] = v;
}
// fmt "state": an entity's state in words, as HA shows it: a number with its unit ("21.4°", "0.8 W", one decimal at
// most), a binary sensor by its device class (Open / Closed, Detected / Clear, Wet / Dry, On / Off), any other state
// with a capital and spaces ("heat_cool" -> "Heat cool"); unavailable / unknown = "Unavailable"; no value yet = ""
// down: the entity has no usable state now (unavailable; unknown too, except where unknown is normal: a button or
// input button never pressed, a scene never activated, #139)
inline bool down(const std::string &e, const std::string &st) {
  if (st == "unavailable") return true;
  if (st != "unknown") return false;
  const std::string dom = e.substr(0, e.find('.'));
  return dom != "button" && dom != "input_button" && dom != "scene";
}
inline std::string words(const std::string &e) {
  const std::string *st = get(e, "");
  if (!st) return "";
  if (down(e, *st)) return "Unavailable";
  const std::string dom = e.substr(0, e.find('.'));
  if (dom == "binary_sensor") {
    const std::string *dc = get(e, "device_class");
    const std::string c = dc ? *dc : "";
    const bool on = *st == "on";
    static const char *const OPEN[] = {"door", "window", "opening", "garage_door"};
    static const char *const SEEN[] = {"motion", "occupancy", "presence"};
    if (std::any_of(std::begin(OPEN), std::end(OPEN), [&](const char *x) { return c == x; })) return on ? "Open" : "Closed";
    if (std::any_of(std::begin(SEEN), std::end(SEEN), [&](const char *x) { return c == x; })) return on ? "Detected" : "Clear";
    if (c == "moisture") return on ? "Wet" : "Dry";
    return on ? "On" : "Off";
  }
  char *end = nullptr;
  const double x = strtod(st->c_str(), &end);
  if (end != st->c_str() && !*end && std::isfinite(x)) {
    char b[24];
    const double r = std::round(x * 10) / 10;
    if (r == std::floor(r)) snprintf(b, sizeof b, "%.0f", r); else snprintf(b, sizeof b, "%.1f", r);
    const std::string *u = get(e, "unit_of_measurement");
    std::string unit = u ? *u : "";
    if (unit == "\xC2\xB0" "C" || unit == "\xC2\xB0" "F") unit = "\xC2\xB0";
    if (unit.empty()) return b;
    return std::string(b) + (unit == "\xC2\xB0" || unit == "%" ? "" : " ") + unit;
  }
  std::string w = *st;
  for (char &c : w) if (c == '_') c = ' ';
  if (!w.empty()) w[0] = (char) toupper((unsigned char) w[0]);
  return w;
}
inline void bind_raw(ArduinoJson::JsonVariantConst b, ArduinoJson::JsonObject out, const char *key, std::vector<Pair> *pairs) {
  const std::string e = b["e"] | "", a = b["a"] | "", fmt = b["fmt"] | "";
  if (void (*fresh)() = S().mirror ? nullptr : local(e)) {
    auto &f = S().freshed;
    if (std::find(f.begin(), f.end(), e) == f.end()) { f.push_back(e); fresh(); }
  }
  auto use = [&](const std::string &aa) { if (pairs && std::find(pairs->begin(), pairs->end(), Pair{e, aa}) == pairs->end()) pairs->push_back({e, aa}); };
  const std::string *st = get(e, "");
  const bool on = st && *st == "on";
  if (fmt == "on") { use(""); out[key] = on; return; }
  if (fmt == "playing") { use(""); out[key] = st && *st == "playing"; return; }
  if (fmt == "media") {  // a player as one short line (the small Media card, #182): playing / paused = the track's title (no title: Playing /
    // Paused; the tile is lit while it plays), else its state
    use(""); use("media_title");
    if (st && (*st == "playing" || *st == "paused")) {
      const std::string *ti = get(e, "media_title");
      out[key] = ti && !ti->empty() ? *ti : std::string(*st == "playing" ? "Playing" : "Paused");
    } else out[key] = words(e);
    return;
  }
  if (fmt == "pct") { use(a.empty() ? "brightness" : a); out[key] = pct(e, a.empty() ? "brightness" : a.c_str()); return; }
  if (fmt == "avail") {
    use("");
    out[key] = e.empty() || (st && st->empty()) ? "missing" : st && down(e, *st) ? "unavailable" : "default";
    return;
  }
  if (fmt == "dim") {  // a dimmable light: any colour mode but onoff (HA supported_color_modes); a switch never
    use("supported_color_modes");
    if (e.rfind("switch.", 0) == 0) { out[key] = false; return; }
    const std::string *m = get(e, "supported_color_modes");
    bool dim = !m || m->empty();
    for (const char *k : {"brightness", "color_temp", "hs", "xy", "rgb", "white"}) if (m && m->find(k) != std::string::npos) dim = true;
    out[key] = dim;
    return;
  }
  if (fmt == "light") {
    use(""); use("brightness");
    if (!st || st->empty() || *st == "unavailable" || *st == "unknown") { out[key] = ""; return; }  // "": no such entity
    if (!on) { out[key] = "Off"; return; }
    const double br = num(get(e, "brightness"));
    out[key] = std::isfinite(br) ? "On · " + std::to_string(pct(e, "brightness")) + "%" : std::string("On");
    return;
  }
  if (fmt == "num") {  // a number attribute (temperature, current_temperature, min_temp): missing / None = no prop
    use(a);
    const double x = num(get(e, a));
    if (std::isfinite(x)) out[key] = x;
    return;
  }
  if (fmt == "frac") {  // a 0-1 attribute (volume_level) as 0-100; missing / None = no prop
    use(a);
    const double x = num(get(e, a));
    if (std::isfinite(x)) out[key] = (int) std::lround(LV_CLAMP(0.0, x, 1.0) * 100);
    return;
  }
  if (fmt == "art") {  // a picture attribute as an image address (the Media feed's art, core/media_source.cpp)
    use(a);
    const std::string *v = get(e, a);
    std::string u = v && *v != "None" ? *v : std::string();
    const std::string &ha = fw::dev::ha_link::url();
    if (u.size() > 1 && u[0] == '/' && u[1] != '/' && !ha.empty()) u = ha + u;
    out[key] = u;
    return;
  }
  if (fmt == "time" || fmt == "day") { use(a); const std::string *v = get(e, a); out[key] = v ? when(*v, fmt == "day") : std::string(); return; }
  if (fmt == "level") {  // a light / switch as one short value: "Off", "64%" (a dimmable light on), "On"; "" unavailable
    use(""); use("brightness");
    if (!st || st->empty() || *st == "unavailable" || *st == "unknown") { out[key] = ""; return; }  // "": no such entity
    if (!on) { out[key] = "Off"; return; }
    out[key] = std::isfinite(num(get(e, "brightness"))) ? std::to_string(pct(e, "brightness")) + "%" : std::string("On");
    return;
  }
  if (fmt == "state") { use(""); use("unit_of_measurement"); use("device_class"); out[key] = words(e); return; }
  if (fmt == "name") {  // the friendly name; none (a missing entity): the bind's "fallback" (the screen's own label), else the id
    use("friendly_name");
    const std::string *n = get(e, "friendly_name");
    const char *fb = b["fallback"] | (const char *) nullptr;
    out[key] = n && !n->empty() ? *n : fb ? std::string(fb) : e;
    return;
  }
  use(a);
  const std::string *v = get(e, a);
  out[key] = v ? *v : "";
}
// props with binds -> props with values (the pairs read go to `pairs`)
inline void resolve(Props in, ArduinoJson::JsonDocument &out, std::vector<Pair> *pairs) {
  ArduinoJson::JsonObject o = out.to<ArduinoJson::JsonObject>();
  for (ArduinoJson::JsonPairConst kv : in) {
    if (is_bind(kv.value())) {
      bind_value(kv.value(), o, kv.key().c_str(), pairs);
      // a bool prop bound to a feed (Hero block accent): the feed's "true" / "false" become a real bool, so
      // components read p["accent"] | false as they would a literal
      const char *v = o[kv.key()] | "";
      if (!strcmp(v, "true")) o[kv.key()] = true;
      else if (!strcmp(v, "false")) o[kv.key()] = false;
    } else o[kv.key()] = kv.value();
  }
}

// a spec node's "show" bind travels with its props under this key; bound() / refresh() turn it into visibility and
// never hand it to the component
constexpr const char *SHOW_KEY = "__show";
inline void apply_show(lv_obj_t *obj, ArduinoJson::JsonDocument &p) {
  if (p[SHOW_KEY].isNull()) return;
  ArduinoJson::JsonVariant v = p[SHOW_KEY];
  const std::string s = v.is<bool>() ? (v.as<bool>() ? "1" : "") : v.is<double>() ? (v.as<double>() != 0 ? "1" : "") : std::string(v | "");
  const bool hide = s.empty() || s == "0" || s == "off" || s == "false";
  if (obj && hide != lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, hide);
  p.remove(SHOW_KEY);
}
inline Bound *bound_of(lv_obj_t *obj) {
  for (Bound *b : S().bounds)
    if (b->obj == obj) return b;
  return nullptr;
}
// parking screens: never-loaded LVGL screens that hold the kept pages not shown (core/device.cpp)
inline std::set<lv_obj_t *> &parks() { static std::set<lv_obj_t *> s; return s; }
// obj sits on a parking screen (a kept page that is not shown): its binds wait, its data is kept
inline bool asleep(lv_obj_t *obj) { return obj && parks().count(lv_obj_get_screen(obj)); }
// the store values again, through the component's update path (silent)
inline void refresh(Bound *b) {
  b->dirty = false;
  ArduinoJson::JsonDocument spec, p;
  deserializeJson(spec, b->spec);
  resolve(spec.as<Props>(), p, nullptr);
  apply_show(b->obj, p);
  // the margins are the screen layout's placement (the list layout's group gap above a node), not the component's
  // look: an update path that restyles its root (refill, remove_style_all) would drop them, so they are put back
  const int32_t mt = lv_obj_get_style_margin_top(b->obj, LV_PART_MAIN), mb = lv_obj_get_style_margin_bottom(b->obj, LV_PART_MAIN);
  Quiet q;
  update_child(b->c, b->obj, p.as<Props>());
  if (lv_obj_get_style_margin_top(b->obj, LV_PART_MAIN) != mt) lv_obj_set_style_margin_top(b->obj, mt, 0);
  if (lv_obj_get_style_margin_bottom(b->obj, LV_PART_MAIN) != mb) lv_obj_set_style_margin_bottom(b->obj, mb, 0);
  if (b->dim) lv_obj_set_style_opa(b->obj, (lv_opa_t) lroundf(255 * tokens::comp::ha_unconfirmed), 0);  // an update that restyled its root
}
// dimmed while it reads a value Home Assistant has not confirmed since it reconnected (State::unconfirmed)
inline void set_dim(Bound *b, bool on) {
  if (b->dim == on) return;
  if (on) b->opa_before = lv_obj_get_style_opa(b->obj, LV_PART_MAIN);
  b->dim = on;
  lv_obj_set_style_opa(b->obj, on ? (lv_opa_t) lroundf(255 * tokens::comp::ha_unconfirmed) : b->opa_before, 0);
}
inline void put(const std::string &e, const std::string &a, const std::string &v);
inline void tick(lv_timer_t *) {
  S().freshed.clear();  // the next build (or re-bind) asks the local sources again
  const uint32_t now = lv_tick_get();
  if (S().connected) {  // states Home Assistant never answered: missing ("")
    for (const Pair &p : std::vector<Pair>(S().wants)) {
      if (!p.second.empty() || get(p.first)) continue;
      auto w = S().wanted_at.find(p.first);
      const uint32_t since = w == S().wanted_at.end() ? S().connected_at : std::max(w->second, S().connected_at);
      if (lv_tick_diff(now, since) >= MISSING_MS) put(p.first, "", "");
    }
  }
  const bool unsure = S().connected && !S().unconfirmed.empty() && lv_tick_diff(now, S().connected_at) >= UNCONFIRMED_MS;
  // a refresh can delete other bound objects (an items Grid rebuilds its cells: their Bounds are freed), so each one in
  // the copy is checked to be still live before it is touched (the Timer chips crashed the panel)
  for (Bound *b : std::vector<Bound *>(S().bounds)) {
    if (std::find(S().bounds.begin(), S().bounds.end(), b) == S().bounds.end()) continue;
    if (b->hold_until && (int32_t) (now - b->hold_until) >= 0) { b->hold_until = 0; b->dirty = true; }
    if (b->dirty && !b->hold_until && !asleep(b->obj)) refresh(b);  // a hidden (kept) page: the data only, its widgets wait
    if (std::find(S().bounds.begin(), S().bounds.end(), b) == S().bounds.end()) continue;
    set_dim(b, unsure && std::any_of(b->pairs.begin(), b->pairs.end(), [](const Pair &p) { return S().unconfirmed.count(p); }));
  }
}
// a kept page shown again: what changed while it was hidden reaches its widgets before its first frame
inline void wake(lv_obj_t *root) {
  for (Bound *b : std::vector<Bound *>(S().bounds)) {
    if (std::find(S().bounds.begin(), S().bounds.end(), b) == S().bounds.end() || !b->dirty || b->hold_until) continue;
    for (lv_obj_t *o = b->obj; o; o = lv_obj_get_parent(o))
      if (o == root) { refresh(b); break; }
  }
}
inline void start_timer() {
  if (!S().timer) S().timer = lv_timer_create(tick, 20, nullptr);
}

inline bool matches(const Bound *b, const std::string &v) {
  if (!b->expect_pct) {
    if (b->expect == v) return true;
    const double x = num(&v), y = num(&b->expect);  // numbers: "21" == "21.0"
    return std::isfinite(x) && std::isfinite(y) && std::fabs(x - y) < 1e-6;
  }
  const double x = num(&v);
  return std::isfinite(x) && (int) std::lround(LV_CLAMP(0.0, x, 255.0) * 100 / 255) == atoi(b->expect.c_str());
}
// something built reads entity e (a local source ticks only then)
inline bool watched(const std::string &e) {
  for (const Bound *b : S().bounds)
    for (const Pair &p : b->pairs)
      if (p.first == e) return true;
  return false;
}
// something built reads attribute a of entity e (a feed tells its own screen from a Home card: the parts each binds)
inline bool watched(const std::string &e, const std::string &a) {
  for (const Bound *b : S().bounds)
    for (const Pair &p : b->pairs)
      if (p.first == e && p.second == a) return true;
  return false;
}
// the host's new value: kept; bound components that read it repaint on the next tick (from a shallow stack)
inline void put(const std::string &e, const std::string &a, const std::string &v) {
  State &s = S();
  s.unconfirmed.erase({e, a});  // Home Assistant sent it again: live (the same value too)
  auto it = s.store.find({e, a});
  if (it != s.store.end() && it->second == v) return;
  s.store[{e, a}] = v;
  for (auto f : s.put_hooks) f(e, a, v);  // a changed value only (a toast sends its own id / time)
  for (Bound *b : s.bounds) {
    if (std::find(b->pairs.begin(), b->pairs.end(), Pair{e, a}) == b->pairs.end()) continue;
    if (b->hold_until && b->expect_pair == Pair{e, a} && matches(b, v)) b->hold_until = 0;  // confirmed
    b->dirty = true;
  }
  // a media player that stopped (off, idle, standby, gone): its track is over. Home Assistant drops the track's
  // attributes then, but the panel's HA API never sends an attribute's removal (an attribute subscription only hears
  // values), so the last track (and its picture, whose token HA stops taking: 403) would stay. Taken as gone here;
  // a player that keeps them while idle sends them again with its next change.
  if (a.empty() && !e.compare(0, 13, "media_player.") &&
      (v == "off" || v == "idle" || v == "standby" || v == "unavailable" || v == "unknown" || v.empty()))
    for (const char *k : {"media_title", "media_artist", "media_album_name", "entity_picture", "media_position",
                          "media_duration", "media_position_updated_at"})
      if (s.store.count({e, k})) put(e, k, "");
}

// build component `comp` with `spec` (props, binds allowed) into parent; returns its root (nullptr = not built)
inline lv_obj_t *bound(lv_obj_t *parent, const char *comp, Props spec) {
  const Component *c = find(comp);
  if (!c) return nullptr;
  auto *b = new Bound;
  b->c = c;
  serializeJson(spec, b->spec);
  ArduinoJson::JsonDocument p;
  resolve(spec, p, &b->pairs);
  ArduinoJson::JsonDocument show;
  if (!p[SHOW_KEY].isNull()) { show[SHOW_KEY] = p[SHOW_KEY]; p.remove(SHOW_KEY); }
  const uint32_t before = lv_obj_get_child_count(parent);
  c->build(parent, p.as<Props>());
  if (lv_obj_get_child_count(parent) <= before) { delete b; return nullptr; }
  b->obj = lv_obj_get_child(parent, -1);
  apply_show(b->obj, show);
  for (const Pair &pr : b->pairs) want(pr.first, pr.second);
  S().bounds.push_back(b);
  lv_obj_add_event_cb(b->obj, [](lv_event_t *e) {
    auto *b = (Bound *) lv_event_get_user_data(e);
    auto &v = S().bounds;
    v.erase(std::remove(v.begin(), v.end(), b), v.end());
    delete b;
  }, LV_EVENT_DELETE, b);
  start_timer();
  return b->obj;
}
// obj (built by bound()) takes new props / binds (a screen parameter changed: another entity): the pairs are read
// again, wanted, any hold dropped, and the component moves there through its update path (silent)
inline bool rebind(lv_obj_t *obj, Props spec) {
  Bound *b = bound_of(obj);
  if (!b) return false;
  b->spec.clear();
  serializeJson(spec, b->spec);
  b->pairs.clear();
  ArduinoJson::JsonDocument p;
  resolve(spec, p, &b->pairs);
  for (const Pair &pr : b->pairs) want(pr.first, pr.second);
  b->hold_until = 0;
  refresh(b);
  return b->c && b->c->update;  // false: no update path (a Pull request row) took the props; the caller builds it again
}
// instant feedback: keep the store off obj until (e, a) == expect or ms pass, then show what HA says
// pct = expect is 0-100 of a 0-255 attribute (brightness_pct sent, brightness reported)
inline void hold(lv_obj_t *obj, uint32_t ms, const std::string &e = "", const std::string &a = "", const std::string &expect = "", bool pct = false) {
  Bound *b = bound_of(obj);
  if (!b) return;
  b->hold_until = lv_tick_get() + ms;
  if (!b->hold_until) b->hold_until = 1;
  b->expect_pair = {e, a};
  b->expect = expect;
  b->expect_pct = pct;
  if (!e.empty() && !expect.empty()) {  // already there (HA was quicker than the tap's animation): settle at once
    const std::string *v = get(e, a);
    if (v && matches(b, *v)) b->hold_until = 0;
  }
}
inline bool held(lv_obj_t *obj) {
  Bound *b = bound_of(obj);
  return b && b->hold_until;
}

// ---- actions (closed whitelist)
inline const char *act(lv_obj_t *from, const char *service, const char *entity, const char *data_json = "") {
  const std::string svc = service ? service : "", ent = entity ? entity : "";
  const bool light = ent.rfind("light.", 0) == 0, climate = ent.rfind("climate.", 0) == 0, media = ent.rfind("media_player.", 0) == 0;
  if (svc.rfind("light.", 0) == 0 && !light) return "not a light";
  if (svc.rfind("climate.", 0) == 0 && !climate) return "not a climate entity";
  if (svc.rfind("media_player.", 0) == 0 && !media) return "not a media player";
  if (svc.rfind("cover.", 0) == 0 && ent.rfind("cover.", 0) != 0) return "not a cover";
  if (svc.rfind("lock.", 0) == 0 && ent.rfind("lock.", 0) != 0) return "not a lock";
  if (svc.rfind("vacuum.", 0) == 0 && ent.rfind("vacuum.", 0) != 0) return "not a vacuum";
  if (svc.rfind("switch.", 0) == 0 && ent.rfind("switch.", 0) != 0) return "not a switch";
  for (const char *dom : {"script.", "scene.", "automation.", "button.", "fan.", "input_boolean."})  // the Action tile: its own domain only
    if (svc.rfind(dom, 0) == 0 && ent.rfind(dom, 0) != 0) return "not an entity of that service's domain";
  ArduinoJson::JsonDocument data;
  if (data_json && *data_json && deserializeJson(data, data_json)) return "data is not JSON";
  auto only = [&](const char *key) {  // the data holds exactly this one key
    if (data.size() != 1 || data[key].isNull()) return false;
    return true;
  };
  if (svc == "climate.set_temperature") {
    if (!only("temperature") || !data["temperature"].is<double>()) return "climate.set_temperature takes temperature";
    const double t = data["temperature"].as<double>();
    if (!std::isfinite(t) || t < 0 || t > 50) return "temperature outside 0..50";
  } else if (svc == "climate.set_hvac_mode") {
    static const char *const MODES[] = {"off", "heat", "cool", "heat_cool", "auto", "dry", "fan_only"};
    const std::string m = data["hvac_mode"] | "";
    if (!only("hvac_mode") || std::none_of(std::begin(MODES), std::end(MODES), [&](const char *x) { return m == x; })) return "hvac_mode is one of off, heat, cool, heat_cool, auto, dry, fan_only";
  } else if (svc == "climate.set_preset_mode") {
    const std::string m = data["preset_mode"] | "";
    if (!only("preset_mode") || m.empty() || m.size() > 32) return "climate.set_preset_mode takes preset_mode (a short name)";
    for (char c : m) if (!(isalnum((unsigned char) c) || c == '_' || c == ' ' || c == '-')) return "preset_mode: letters, digits, space, _ or -";
  } else if (svc == "light.turn_on") {
    for (ArduinoJson::JsonPairConst kv : data.as<ArduinoJson::JsonObjectConst>())
      if (strcmp(kv.key().c_str(), "brightness_pct")) return "light.turn_on takes brightness_pct only";
    if (data["brightness_pct"].is<double>()) data["brightness_pct"] = (int) LV_CLAMP(0.0, std::round(data["brightness_pct"].as<double>()), 100.0);
  } else if (svc == "media_player.volume_set") {
    if (!only("volume_level") || !data["volume_level"].is<double>()) return "media_player.volume_set takes volume_level";
    const double v = data["volume_level"].as<double>();
    if (!std::isfinite(v) || v < 0 || v > 1) return "volume_level outside 0..1";
  } else if (svc == "media_player.select_source") {  // a Spotify Connect device (the Media speaker sheet): its name
    const std::string o = data["source"] | "";
    if (!only("source") || o.empty() || o.size() > 64) return "media_player.select_source takes source (a device name)";
    for (char c : o) if ((unsigned char) c < 0x20 || c == '"' || c == '\\') return "source: a plain name";
  } else if (svc == "cover.set_cover_position" || svc == "cover.set_cover_tilt_position") {
    const char *k = svc == "cover.set_cover_position" ? "position" : "tilt_position";
    if (!only(k) || !data[k].is<double>()) return "cover position: position / tilt_position 0..100";
    data[k] = (int) LV_CLAMP(0.0, std::round(data[k].as<double>()), 100.0);
  } else if (svc == "vacuum.set_fan_speed") {
    const std::string f = data["fan_speed"] | "";
    if (!only("fan_speed") || f.empty() || f.size() > 24) return "vacuum.set_fan_speed takes fan_speed (a short name)";
    for (char c : f) if (!(isalnum((unsigned char) c) || c == '_' || c == ' ' || c == '-')) return "fan_speed: letters, digits, space, _ or -";
  } else if (svc == "vacuum.send_command") {  // only the room clean (Roborock app_segment_clean)
    if (data.size() != 2 || strcmp(data["command"] | "", "app_segment_clean") || !data["params"][0]["segments"].is<ArduinoJson::JsonArrayConst>())
      return "vacuum.send_command: app_segment_clean with segments only";
    for (ArduinoJson::JsonVariantConst x : data["params"][0]["segments"].as<ArduinoJson::JsonArrayConst>())
      if (!x.is<int>() || x.as<int>() < 0 || x.as<int>() > 999) return "segments are room numbers";
  } else if (svc == "select.select_option") {  // a Vacuum mode pick (cleaning mode, water): one option name
    if (ent.rfind("select.", 0) != 0) return "not a select";
    const std::string o = data["option"] | "";
    if (!only("option") || o.empty() || o.size() > 32) return "select.select_option takes option (a short name)";
    for (char c : o) if (!(isalnum((unsigned char) c) || c == '_' || c == ' ' || c == '-' || c == '+')) return "option: letters, digits, space, _, - or +";
  } else if (svc == "cover.open_cover" || svc == "cover.close_cover" || svc == "cover.stop_cover" ||
             svc == "lock.lock" || svc == "lock.unlock" || svc == "lock.open" || svc == "vacuum.start" ||
             svc == "vacuum.pause" || svc == "vacuum.return_to_base" ||
             svc == "light.turn_off" || svc == "light.toggle" || svc == "switch.toggle" ||
             svc == "switch.turn_on" || svc == "switch.turn_off" || svc == "media_player.media_play_pause" ||
             svc == "media_player.media_next_track" || svc == "media_player.media_previous_track" ||
             svc == "script.turn_on" || svc == "scene.turn_on" || svc == "automation.trigger" || svc == "button.press" || svc == "input_button.press" ||
             svc == "fan.toggle" || svc == "input_boolean.toggle" || svc == "automation.toggle") {
    if (data.size()) return "no data for this action";
  } else return "action not allowed";
  ArduinoJson::JsonDocument ev;
  ev["service"] = svc;
  ev["entity"] = ent;
  ev["data"] = data.isNull() ? ArduinoJson::JsonVariant() : data.as<ArduinoJson::JsonVariant>();
  std::string evs, ds;
  serializeJson(ev, evs);
  if (!data.isNull()) serializeJson(data, ds);
  if (from) emit(from, "ha", evs.c_str());
  if (S().act_sink) S().act_sink(svc.c_str(), ent.c_str(), ds.c_str());
  return "";
}

// ---- asks (an adapter's read of an HA action's reply; closed list)
inline void on_ask(AskSink f) { S().ask_sink = f; }
// calendar.get_events {"entity_id": "calendar.x", "start_date_time": "...", "end_date_time": "..."} (the Bins feed)
// and weather.get_forecasts {"entity_id": "weather.x", "type": "hourly" | "daily"} (the Weather feed) only. Returns ""
// = sent (done runs once with the reply, or ok false), else why not (done never runs). No host = "no host".
inline const char *ask(const char *service, const char *data_json, AskDone done, void *ctx) {
  const std::string svc = service ? service : "";
  ArduinoJson::JsonDocument d;
  if (!data_json || deserializeJson(d, data_json) || !d.is<ArduinoJson::JsonObject>()) return "data is not JSON";
  const bool cal = svc == "calendar.get_events", wx = svc == "weather.get_forecasts";
  if (!cal && !wx) return "ask not allowed";
  const std::string en = d["entity_id"] | "";
  if (cal && (en.rfind("calendar.", 0) != 0 || en.size() > 96)) return "not a calendar";
  if (wx && (en.rfind("weather.", 0) != 0 || en.size() > 96)) return "not a weather entity";
  for (ArduinoJson::JsonPairConst kv : d.as<ArduinoJson::JsonObjectConst>()) {
    const std::string k = kv.key().c_str();
    if (cal && k != "entity_id" && k != "start_date_time" && k != "end_date_time") return "calendar.get_events takes entity_id, start_date_time, end_date_time";
    if (wx && k != "entity_id" && k != "type") return "weather.get_forecasts takes entity_id, type";
    if (!kv.value().is<const char *>() || strlen(kv.value().as<const char *>()) > 96) return "ask: text values";
  }
  if (wx && strcmp(d["type"] | "", "hourly") && strcmp(d["type"] | "", "daily") && strcmp(d["type"] | "", "twice_daily")) return "weather.get_forecasts: type hourly, daily or twice_daily";
  if (!S().ask_sink) return "no host";
  const uint32_t id = S().next_ask++;
  S().asks[id] = {done, ctx};
  std::string ds;
  serializeJson(d, ds);
  S().ask_sink(id, svc.c_str(), ds.c_str());
  return "";
}
inline void answer(uint32_t id, bool ok, const std::string &json) {
  auto it = S().asks.find(id);
  if (it == S().asks.end()) return;
  const auto w = it->second;
  S().asks.erase(it);
  if (w.first) w.first(w.second, ok, json);
}

// ---- feed settings (CONTRACT.md C51): which adapter fills a feed and with what (the spec's "feeds", per screen)
inline const std::string &feed_config(const std::string &e) {
  static const std::string none;
  auto it = S().feeds.find(e);
  return it == S().feeds.end() ? none : it->second;
}
// a local entity (a feed) nothing reads now whose data may be old: the next bind's first read runs its round again
inline void stale_local(const std::string &e) {
  auto &f = S().freshed;
  f.erase(std::remove(f.begin(), f.end(), e), f.end());
}
inline void set_feed_config(const std::string &e, const std::string &cfg) {
  if (feed_config(e) == cfg) return;
  S().feeds[e] = cfg;
  // the adapter reads the new settings at once while something shows it; else the next bind's first read (or its
  // tick) does (#177: a screen nothing uses reads nothing, not even once)
  if (!watched(e)) { stale_local(e); return; }
  if (auto f = S().mirror ? nullptr : local(e)) f();
}
}  // namespace ha
}  // namespace fw
