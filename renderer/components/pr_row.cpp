// Pull request row: one pull request in a list (the GitHub screen, #66: concept A "pipeline rows"), on the contract
// (renderer/CONTRACT.md, "contract": 2). Rows are not boxed: a hairline on top separates them, as the List row's.
//   top      the over line (type label, caps, text-dim: "SEEDLING · #1290", "..." past the room) and, at the end, the
//            status as a Status chip's look (tint:<tone> pill at chip-h, the large chip's dot-lg and type label words): "CI FAIL", "APPROVED"
//   title    type title, text, one line, "..."
//   checks   the checks as a pipeline of pips (one per check, in order: pass ok, fail error, running warn (amber, whatever the accent) + the
//            Motion pulse, skipped line-hi), their count ("2 of 3 checks", c-meta) and at the end the change size and age
//            ("+120 −14 · 3d", c-meta). No checks: the words alone ("no checks").
//   compact  one smaller line (size compact: the recently merged list), pr-row-sm-h tall: the over line (label,
//            text-dim), the title (type body, text-dim, the free width, "...") and the age at the end (prop end, c-meta)
// tone: ok | warn | error | working (accent) | info (blue) | idle (text-dim). Static (no taps yet): a new item = the row
// again (a feed's list).
#include "fw.h"
#include "fx.h"
#include <cstring>
#include <string>

namespace {
const char *tone_of(const char *t) {  // a closed list: feed data never names a token
  static const char *const T[] = {"ok", "warn", "error", "working", "info", "idle"};
  for (const char *x : T) if (!strcmp(t, x)) return x;
  return "idle";
}
const char *dot_bg(const char *t) {
  static const char *const T[] = {"ok", "warn", "error", "working", "info", "idle"};
  static const char *const B[] = {"bg:ok", "bg:warn", "bg:error", "bg:accent", "bg:blue", "bg:text-dim"};
  for (int i = 0; i < 6; i++) if (!strcmp(t, T[i])) return B[i];
  return "bg:text-dim";
}
const char *tint(const char *t) {
  static const char *const T[] = {"ok", "warn", "error", "working", "info", "idle"};
  static const char *const B[] = {"tint:ok", "tint:warn", "tint:error", "tint:accent", "tint:blue", "tint:text-dim"};
  for (int i = 0; i < 6; i++) if (!strcmp(t, T[i])) return B[i];
  return "tint:text-dim";
}
void pip(lv_obj_t *row, const std::string &c) {
  lv_obj_t *o = fx::box(row, "free");
  for (const char *t : {"w:pr-pip-w", "h:pr-pip-h", "radius:round"}) fx::use(o, t);
  fx::use(o, c == "pass" ? "bg:ok" : c == "fail" ? "bg:error" : c == "run" ? "bg:warn" : "bg:line-hi");  // running: amber, the same in every accent
  if (c == "run") fx::pulse(o);
}
}  // namespace

FW_COMPONENT(pr_row, "Pull request row", "components", R"({
  "about": "One pull request in a list: its repository and number, where it stands, its title, and its checks as a row of pips.",
  "contract": 2,
  "parts": [],
  "frame": [464, 152],
  "audit": {"snaps": {"tone": "a row is one item of a feed's list: a new status is the list again, not a transition", "size": "full and compact are different rows: structure"}},
  "props": [
    {"name": "over", "about": "The line above the title: repository and number.", "type": "text", "default": "seedling · #1290"},
    {"name": "title", "about": "The pull request's title.", "type": "text", "default": "Fix the sunrise time drifting by a minute each week"},
    {"name": "status", "about": "Where it stands, in a word or two, such as CI fail or Approved. Empty hides it.", "type": "text", "default": "CI fail"},
    {"name": "tone", "about": "The status's colour: ok, warn, error, working (the accent), info or idle.", "type": "select", "options": ["ok", "warn", "error", "working", "info", "idle"], "default": "error"},
    {"name": "checks", "about": "Its checks in order, comma separated: pass, fail, run or skip. Empty shows no pips.", "type": "text", "default": "pass,fail,pass"},
    {"name": "checks_text", "about": "The words after the pips, such as 2 of 3 checks.", "type": "text", "default": "2 of 3 checks"},
    {"name": "end", "about": "The words at the end of the checks line: the change size and age (compact: the age).", "type": "text", "default": "+120 −14 · 3d"},
    {"name": "size", "about": "full is the three-line row; compact is one smaller line, for recently merged.", "type": "select", "options": ["full", "compact"], "default": "full"}
  ],
  "variants": [
    {"label": "checks failing", "props": {}},
    {"label": "needs review, a check running", "props": {"over": "lantern · #412", "title": "Add a quiet hours schedule to the notification router", "status": "Review", "tone": "warn", "checks": "pass,pass,pass,run", "checks_text": "3 of 4 checks", "end": "+120 −14 · 26h"}},
    {"label": "approved", "props": {"over": "lantern · #409", "title": "Docs: getting started on a Raspberry Pi", "status": "Approved", "tone": "ok", "checks": "pass,pass,pass", "checks_text": "3 of 3 checks", "end": "+210 −3 · 2d"}},
    {"label": "compact, merged", "props": {"size": "compact", "over": "hearth-ui · #84", "title": "Light mode chart colours", "end": "2h"}},
    {"label": "draft, no checks", "props": {"over": "tidepool · #37", "title": "Experiment: ambient screen with drifting dots", "status": "Draft", "tone": "idle", "checks": "", "checks_text": "no checks", "end": "+400 −0 · 12d"}}
  ]
})") {
  const char *status = p["status"] | "", *tone = tone_of(p["tone"] | "idle");
  if (!strcmp(p["size"] | "full", "compact")) {
    lv_obj_t *r = fx::box(parent, "row-mid");
    fx::name(r, "pr_row");
    for (const char *t : {"box", "fill-w", "rule-top", "line:line", "h:pr-row-sm-h", "gap:3"}) fx::use(r, t);
    fx::fit_grid(fx::text(r, p["over"] | "", "type:c-meta", "fg:text-dim", "none"));
    fx::use(fx::text(r, p["title"] | "", "type:body", "fg:text-dim", "dot"), "grow");
    fx::fit_grid(fx::text(r, p["end"] | "", "type:c-meta", "fg:text-dim", "none"));
    return;
  }
  lv_obj_t *root = fx::box(parent, "col");
  fx::name(root, "pr_row");
  for (const char *t : {"box", "fill-w", "rule-top", "line:line", "h:pr-row-h", "gap:2"}) fx::use(root, t);
  lv_obj_t *top = fx::box(root, "row-mid");
  for (const char *t : {"box", "fill-w", "gap:3", "above:4"}) fx::use(top, t);
  fx::use(fx::text(top, p["over"] | "", "type:label", "fg:text-dim", "dot"), "grow");
  if (*status) {
    lv_obj_t *chip = fx::box(top, "row-mid");
    for (const char *t : {"box", "hug", "tall:chip-h", "pad-x:2", "gap:2", "radius:chip"}) fx::use(chip, t);
    fx::use(chip, tint(tone));
    lv_obj_t *d = fx::box(chip, "free");
    for (const char *t : {"w:dot-lg", "h:dot-lg", "radius:round"}) fx::use(d, t);
    fx::use(d, dot_bg(tone));
    fx::fit_grid(fx::text(chip, status, "type:label", "fg:text", "none"));  // the large chip's words, at the row chip's height
  }
  fx::use(fx::text(root, p["title"] | "", "type:title", "fg:text", "dot"), "fill-w");
  lv_obj_t *ck = fx::box(root, "row-mid");
  for (const char *t : {"box", "fill-w", "gap:3"}) fx::use(ck, t);
  const std::string checks = p["checks"] | "";
  if (!checks.empty()) {
    lv_obj_t *pips = fx::box(ck, "row-mid");
    for (const char *t : {"box", "hug", "gap:1"}) fx::use(pips, t);
    size_t a = 0;
    while (a <= checks.size()) {
      size_t b = checks.find(',', a);
      if (b == std::string::npos) b = checks.size();
      if (b > a) pip(pips, checks.substr(a, b - a));
      a = b + 1;
    }
  }
  fx::fit_grid(fx::text(ck, p["checks_text"] | "", "type:c-meta", "fg:text-dim", "none"));
  fx::use(fx::box(ck, "free"), "grow");
  fx::fit_grid(fx::text(ck, p["end"] | "", "type:c-meta", "fg:text-dim", "none"));
}
