// Split: a LAYOUT component (pages are made only from components), on the contract
// (renderer/CONTRACT.md, "contract": 2). Two columns over its parent: the left one card-w wide (the art / control
// column: a lock ring, a window, a gauge), space 9, the right one the rest (the words). Each column has a top slot and
// a foot slot (pinned to the column's bottom), so a spec puts nodes in with "in" + "slot": 0 left top, 1 left foot,
// 2 right top, 3 right foot (core/spec.h).
//   art_w    card (w:card-w), radar (w:radar: the Lightning map's 384 / 256 square) or qr (w:qr-block-w: the QR
//            block's 208 / 140, Set up); art_mid: the art column's top
//            slot centred down the column (a grow above it as well as under it); art_fill: the art column's top slot
//            IS the column (it grows to the column's height, the foot slot stays empty: the Covers window)
//   art      left (default) or right: the art column on the right (flex row reversed, so the slot numbers stay)
//   size     fills its parent (C5: the Page's Body, the whole content box); height content: the parent's width and its
//            taller column's height (both columns hug), so a list layout can put it first with nodes under it
//   columns  a column each, full height: the top slot, a grow spacer, the foot slot; slots stack their nodes with no
//            gap (a section header that isn't first gets layout:group above it: the spec builder's spacing rule),
//            and a full-width node (list row, section header) fills its column
// Nothing relayouts on updates (the nodes inside update themselves). States: none (a layout). Bleed: none.
// Workbench: built alone (not in a spec) or with prop outline, the slots are outlined and named, so the layout reads
// on its own. Contrast: section "layout" (the outline sample only).
#include "fw.h"
#include "fx.h"
#include "spec.h"

namespace {
bool art_right(fw::Props p) { return !strcmp(p["art"] | "left", "right"); }
const char *art_w(fw::Props p) {
  const char *w = p["art_w"] | "card";
  return !strcmp(w, "radar") ? "w:radar" : !strcmp(w, "qr") ? "w:qr-block-w" : "w:card-w";
}
bool hug(fw::Props p) { return !strcmp(p["height"] | "fill", "content"); }
std::string sig(fw::Props p) { return std::string((p["outline"] | false) ? "outline" : "") + (hug(p) ? "|content" : "") + (art_right(p) ? "|right" : "") + "|" + art_w(p) + ((p["art_mid"] | false) ? "|mid" : "") + ((p["art_fill"] | false) ? "|fill" : ""); }
void column(lv_obj_t *c, bool outline, const char *const names[2], bool mid = false, bool fill = false) {
  if (mid) fx::use(fx::box(c, "free"), "grow");  // art middle: the top slot centred down the column
  for (int i = 0; i < 2; i++) {
    if (i && !fill) fx::use(fx::box(c, "free"), "grow");
    lv_obj_t *s = fx::box(c, "col");
    if (fill && !i) for (const char *t : {"grow", "fill-w"}) fx::use(s, t);  // art fill: the top slot is the whole column
    lv_obj_add_flag(s, fw::spec::SLOT);
    fx::slot(s, names[i]);
    if (outline) {  // the workbench sample: each slot a labelled outline
      for (const char *t : {"h:list-row-h", "border:line-hi", "pad:4"}) fx::use(s, t);
      fx::text(s, names[i], "type:label", "fg:text-dim", "none");
    }
  }
}
}  // namespace

FW_COMPONENT(split, "Split", "components", R"({
  "about": "A layout: two columns over the screen, a card-wide one for the picture or control and the rest for the words, each with a top and a foot slot.",
  "contract": 2,
  "parts": [],
  "frame": [480, 400],
  "slots": 4,
  "props": [
    {"name": "art", "about": "Which side the card-wide column for the picture or control is on: left, or right with the words first (the Lightning map). The slots keep their numbers: 0 and 1 are always the picture column.", "type": "select", "options": ["left", "right"], "default": "left"},
    {"name": "art_w", "about": "How wide the picture column is: card (a Home card's width), radar (the Lightning radar's square, wider) or qr (a QR code block's width, narrower).", "type": "select", "options": ["card", "radar", "qr"], "default": "card"},
    {"name": "art_mid", "about": "Centres the picture column's top slot down the screen instead of at the top (the Lightning radar).", "type": "bool", "default": false},
    {"name": "art_fill", "about": "Makes the picture column's top slot the whole column, for a picture as tall as the screen (the Blinds window).", "type": "bool", "default": false},
    {"name": "height", "about": "fill takes the whole screen; content is as tall as its taller column, so it can sit at the top of a scrolling list with more under it (a pull request's details above its checks).", "type": "select", "options": ["fill", "content"], "default": "fill"},
    {"name": "outline", "about": "For previews only: outlines the two columns and their top and foot areas so you can see where things go.", "type": "bool", "default": false}
  ],
  "variants": [
    {"label": "slots", "props": {"outline": true}},
    {"label": "art right", "props": {"outline": true, "art": "right"}},
    {"label": "art qr", "props": {"outline": true, "art_w": "qr"}},
    {"label": "content height", "props": {"outline": true, "art": "right", "art_w": "qr", "height": "content"}}
  ]
})") {
  lv_obj_t *root = fx::box(parent, "free");
  // height content: as tall as its taller column, the parent's width (a block in a scrolling list, things under it)
  for (const char *t : {hug(p) ? "hug" : "fill", hug(p) ? "fill-w" : "fill", art_right(p) ? "row-top-rev" : "row-top", "gap:9"}) fx::use(root, t);
  fx::name(root, "split");
  fw::shape(root, sig(p));
  const bool o = (p["outline"] | false) || fw::spec::alone(parent);  // alone (workbench): show the slots
  static const char *const LN[2] = {"left", "left foot"}, *const RN[2] = {"right", "right foot"};
  lv_obj_t *l = fx::box(root, "col");
  for (const char *t : {hug(p) ? "hug" : "fill", art_w(p)}) fx::use(l, t);
  column(l, o, LN, p["art_mid"] | false, p["art_fill"] | false);
  lv_obj_t *r = fx::box(root, "col");
  for (const char *t : {hug(p) ? "hug" : "fill", "grow-w"}) fx::use(r, t);
  column(r, o, RN);
}

FW_UPDATE(split) { return fw::shape(root, sig(p)); }  // a spec rebinding its nodes keeps them inside: only the outline sample builds it again
