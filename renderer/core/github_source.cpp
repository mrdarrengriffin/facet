// The GitHub feed (#66): the reserved entity panel.github the GitHub screen binds to. On the Feed base (core/feed.h).
// Same file on the panels and in WASM.
//   needs_n / needs_line     the pull requests that need you: how many ("3") and what they are ("2 reviews · 1 failing")
//   mine_n / mine_line       your open pull requests: the same
//   needs / mine             JSON lists of Pull request rows (components/pr_row.cpp): over, title, status, tone
//   merged                   JSON list of compact rows: recently merged (yours and the ones you reviewed)
//   card_value / card_sub    the Home card: your open pull requests, big ("10"), and "open"
//   card_badge               how many need you, the card's Count badge ("3"; "0" = none)
// Adapters: github (the GitHub API, keyless with a username: public repositories; fill() below) and sample
// (core/github.h's story + merged rows). With the optional read-only token (core/device.h github_link) every read
// carries it: private repositories too, 5,000 requests an hour.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include "device.h"
#include "feed.h"
#include "ha.h"
#include "fw.h"
#include "github.h"
#include "net.h"


namespace fw::dev::github_source {
namespace {
std::string age(double h) {
  char b[16];
  if (h < 1) snprintf(b, sizeof b, "now");
  else if (h < 24) snprintf(b, sizeof b, "%dh", (int) h);
  else snprintf(b, sizeof b, "%dd", (int) (h / 24));
  return b;
}
bool is(const char *a, const char *b) { return a && !strcmp(a, b); }
std::string over(const fw::gh::PR &p) {  // the repository's name (not its owner: the row is narrow) and the number
  const char *sl = strrchr(p.repo, '/');
  return std::string(sl ? sl + 1 : p.repo) + " \xC2\xB7 #" + std::to_string(p.number);
}
// the checks line: the pips ("pass,fail,run"), their count ("2 of 3 checks") and the change size + age ("+120 −14 · 3d")
void checks(const fw::gh::PR &p, ArduinoJson::JsonObject r) {
  std::string l;
  int ok = 0;
  for (const auto &c : p.checks) {
    const char *k = is(c.state, "pass") ? "pass" : is(c.state, "fail") ? "fail" : is(c.state, "pending") ? "run" : "skip";
    l += (l.empty() ? "" : ",") + std::string(k), ok += is(c.state, "pass");
  }
  r["checks"] = l;
  r["checks_text"] = p.checks.empty() ? "no checks" : std::to_string(ok) + " of " + std::to_string(p.checks.size()) + " checks";
  r["end"] = "+" + std::to_string(p.additions) + " \xE2\x88\x92" + std::to_string(p.deletions) + " \xC2\xB7 " + age(p.age_h);
}
// where a pull request stands, in a word, and its tone (the row's dot): what needs doing first
void status(const fw::gh::PR &p, bool mine, const char **word, const char **tone) {
  if (is(p.ci, "fail")) { *word = "CI fail", *tone = "error"; return; }
  if (mine) {
    if (p.draft) { *word = "Draft", *tone = "idle"; return; }
    if (is(p.review, "changes")) { *word = "Changes", *tone = "warn"; return; }
    if (is(p.ci, "pending")) { *word = "CI running", *tone = "warn"; return; }  // running: amber, not the accent
    if (is(p.review, "approved")) { *word = "Approved", *tone = "ok"; return; }
    *word = "Waiting", *tone = "idle";
    return;
  }
  *word = is(p.reason, "assigned") ? "Assigned" : "Review", *tone = "warn";
}
int rank(const char *tone) { return !strcmp(tone, "error") ? 0 : !strcmp(tone, "warn") ? 1 : !strcmp(tone, "working") ? 2 : !strcmp(tone, "ok") ? 3 : 4; }
// a row's id (the grid's pick, github.select): its list ("n" needs you, "m" mine) + its place in the feed's order
std::string row_id(bool mine, size_t i) { return std::string(mine ? "m" : "n") + std::to_string(i); }
// Needs you: the one that needs doing first at the top; Mine: as GitHub gave them, the last updated first (drafts and
// ready ones together)
std::string rows(const std::vector<fw::gh::PR> &in, bool mine) {
  std::vector<size_t> l(in.size());
  for (size_t i = 0; i < l.size(); i++) l[i] = i;
  if (!mine) std::stable_sort(l.begin(), l.end(), [&](size_t x, size_t y) {
    const char *w, *tx, *ty;
    status(in[x], mine, &w, &tx), status(in[y], mine, &w, &ty);
    return rank(tx) < rank(ty);
  });
  ArduinoJson::JsonDocument d;
  ArduinoJson::JsonArray a = d.to<ArduinoJson::JsonArray>();
  for (size_t i : l) {
    const fw::gh::PR &p = in[i];
    const char *w, *t;
    status(p, mine, &w, &t);
    ArduinoJson::JsonObject r = a.add<ArduinoJson::JsonObject>();
    r["id"] = row_id(mine, i), r["over"] = over(p), r["title"] = p.title, r["status"] = w, r["tone"] = t;
    checks(p, r);
  }
  std::string s;
  serializeJson(d, s);
  return s;
}
std::string join(std::vector<std::string> v);
// the detail view's fields for one pull request (github.select): the over line, the whole title, the facts (status,
// branch, size, author, review) and every check, failing first
// the detail view's fields for one pull request (github.select; concept A, the old prototype's layout): the repo, number
// and branch line, the whole title, who and how big, up to three status chips (why it needs you or its review, draft,
// CI), the description's first lines, its address for the QR, and every check as a dot (failing first, 10 at most)
void detail(const fw::gh::PR &p, bool mine, const std::function<void(const char *, const std::string &)> &put) {
  const char *sl = strrchr(p.repo, '/');
  const std::string name = sl ? sl + 1 : p.repo;
  put("sel_meta", name + " \xC2\xB7 #" + std::to_string(p.number));
  put("sel_branch", p.head ? p.head : "");  // "head → base", a line of its own (beside the QR there is no room for both)
  put("sel_title", p.title);
  put("sel_by", join({p.author && *p.author ? std::string(p.author) : std::string(), age(p.age_h),
                      p.files > 0 ? std::to_string(p.files) + (p.files == 1 ? " file" : " files") : std::string(),
                      "+" + std::to_string(p.additions) + " \xE2\x88\x92" + std::to_string(p.deletions)}));
  std::vector<std::pair<std::string, std::string>> ch;  // text, tone
  if (!mine) {
    ch.push_back({is(p.reason, "assigned") ? "assigned" : "review", "warn"});
    if (is(p.reason, "both")) ch.push_back({"assigned", "info"});
  } else if (!p.draft)
    ch.push_back(is(p.review, "approved") ? std::make_pair(std::string("approved"), std::string("ok"))
                 : is(p.review, "changes") ? std::make_pair(std::string("changes"), std::string("error"))
                                           : std::make_pair(std::string("review pending"), std::string("idle")));
  if (p.draft) ch.push_back({"draft", "idle"});
  if (is(p.ci, "fail")) ch.push_back({"ci fail", "error"});
  else if (is(p.ci, "pass")) ch.push_back({"ci pass", "ok"});
  else if (is(p.ci, "pending")) ch.push_back({"ci running", "warn"});
  for (int i = 0; i < 3; i++) {
    const std::string k = "sel_chip" + std::to_string(i + 1);
    put(k.c_str(), i < (int) ch.size() ? ch[i].first : "");
    put((k + "_tone").c_str(), i < (int) ch.size() ? ch[i].second : "idle");
  }
  put("sel_body", p.body ? p.body : "");  // "" while it is read (describe)
  put("sel_url", strchr(p.repo, '/') ? "https://github.com/" + std::string(p.repo) + "/pull/" + std::to_string(p.number) : p.url());
  constexpr size_t MAX = 10;  // 2 columns x 5 rows; past it 9 and "+N more"
  std::vector<const fw::gh::Check *> l;
  for (const char *want : {"fail", "pending", "pass", "skip"})
    for (const auto &k : p.checks) {
      const char *st = is(k.state, "fail") ? "fail" : is(k.state, "pending") ? "pending" : is(k.state, "pass") ? "pass" : "skip";
      if (!strcmp(st, want)) l.push_back(&k);
    }
  const size_t shown = l.size() > MAX ? MAX - 1 : l.size();
  ArduinoJson::JsonDocument c;
  ArduinoJson::JsonArray ca = c.to<ArduinoJson::JsonArray>();
  int bad = 0, run = 0;
  for (const auto *k : l) bad += is(k->state, "fail"), run += is(k->state, "pending");
  for (size_t i = 0; i < shown; i++) {
    const char *st = l[i]->state;
    ArduinoJson::JsonObject o = ca.add<ArduinoJson::JsonObject>();
    std::string nm = l[i]->name;  // a badge has no "...": long names (deploy-preview contexts) cut here, on a character, at 16
    if (nm.size() > 16) {  // a large chip in a half-width column holds ~16 caps at either size
      size_t e = 15;
      while (e && ((unsigned char) nm[e] & 0xC0) == 0x80) e--;
      nm = nm.substr(0, e) + "\xE2\x80\xA6";
    }
    o["title"] = nm;
    o["tone"] = is(st, "fail") ? "error" : is(st, "pending") ? "warn" : is(st, "pass") ? "ok" : "idle";
    o["ink"] = is(st, "fail") ? "text" : "dim";  // a failing check reads first; passed and skipped are quieter
  }
  std::string cs;
  serializeJson(c, cs);
  put("sel_checks", cs);
  put("sel_checks_line", join({"checks", l.empty() ? std::string() : std::to_string(l.size()), bad ? std::to_string(bad) + " failing" : "",
                               run ? std::to_string(run) + " running" : ""}));
  put("sel_more", l.size() > MAX ? "+" + std::to_string(l.size() - shown) + " more" : "");
}
std::string join(std::vector<std::string> v) {
  std::string s;
  for (const std::string &x : v) if (!x.empty()) s += (s.empty() ? "" : " \xC2\xB7 ") + x;
  return s;
}
std::string n_of(int n, const char *one, const char *many) { return n ? std::to_string(n) + " " + (n == 1 ? one : many) : ""; }

struct Totals { int rev = -1, asg = -1, mine = -1; };  // a round's search totals (-1 = not read)

class Github : public feed::Feed {
 public:
  Github()
      : Feed("panel.github", 5000, "github",  // a look every 5 s while shown; fill() decides when to read (REFRESH_MS ...)
             {{"needs_n", true, "0"}, {"needs_line", false, ""}, {"mine_n", true, "0"}, {"mine_line", false, ""}, {"needs", false, "[]"},
              {"mine", false, "[]"}, {"merged", false, "[]"}, {"card_value", false, ""}, {"card_sub", false, ""}, {"card_badge", false, "0"},
              {"sel_meta", false, ""}, {"sel_branch", false, ""}, {"sel_title", false, ""}, {"sel_by", false, ""}, {"sel_chip1", false, ""}, {"sel_chip1_tone", false, "idle"},
              {"sel_chip2", false, ""}, {"sel_chip2_tone", false, "idle"}, {"sel_chip3", false, ""}, {"sel_chip3_tone", false, "idle"},
              {"sel_body", false, ""}, {"sel_url", false, ""}, {"sel_checks", false, "[]"}, {"sel_checks_line", false, ""}, {"sel_more", false, ""}}) {}
  // github.select: the row picked (its id, rows()); its detail fields follow every round. false = no such row now
  bool select(const std::string &id) {
    sel_ = id;
    run();
    if (sel_found_ && source() == "github") describe(id);
    return sel_found_;
  }

 protected:
  // The GitHub API, keyless (a username; public repositories only, 60 requests an hour per IP, search 10 a minute), or
  // with the token (github_link: private repositories too, 5,000 an hour, search 30 a minute).
  // A refresh every REFRESH_MS: four searches (review requested, assigned, authored open, authored merged), then per
  // open pull request shown its details (head sha, size), checks and (yours) reviews, only when its updated_at moved
  // or its checks were still running. One read at a time (a queue); a 403 / 429 holds everything until the reset.
  void fill() override {
    const std::string user = cfg()["user"] | "", reviews = cfg()["reviews"] | "me";
    notify_ = cfg()["notify"] | "";
    // notifications (#249): with a token and any event ticked, rounds go on with nothing showing the feed (every BG_MS,
    // on its own timer, bg_timer_); without, the feed runs only while something shows it (the base's look) or is asked
    const bool seen = ha::watched(entity()), bg = background();
    if (bg && !bg_timer_) bg_timer_ = lv_timer_create([](lv_timer_t *t) { ((Github *) lv_timer_get_user_data(t))->background_start(); }, BG_LOOK_MS, this);
    if (bg_only_ && !bg) return;  // a background look (boot, the timer) with notifications off: no read
    if (user != user_ || reviews != reviews_ || github_link::rev() != key_rev_)
      user_ = user, reviews_ = reviews, key_rev_ = github_link::rev(), reset(), hold_until_ = 0;
    if (user_.empty()) { put("needs_line", "Add your GitHub username in this screen's settings"); state(feed::ERROR); return; }
    const uint32_t now = lv_tick_get();
    const bool held = hold_until_ && (int32_t) (hold_until_ - now) > 0;
    // how often: with a token (one GraphQL request a round, 5,000 an hour) every DETAIL_MS while a pull request's details
    // show (the spec's view, a feed setting) and every LIST_MS on the lists; keyless (60 requests an hour) REFRESH_MS
    const bool detail = !strcmp(cfg()["view"] | "", "detail");
    const uint32_t due = !github_link::has_token() ? REFRESH_MS : !seen && bg ? BG_MS : detail ? DETAIL_MS : LIST_MS;
    const uint32_t every = have_ && !missed_ ? due : RETRY_MS;
    // started_ is the round's start | 1 (0 = none): a signed difference, so a start "1 ms ahead" is never a wrap-around
    // (lv_tick_elaps of it read as ~49 days: every round ran twice)
    if (!held && q_.empty() && !reading_ && (!started_ || (int32_t) (lv_tick_get() - started_) >= (int32_t) every - 100)) begin();  // - 100: the |1 and a timer's ms
    if (!have_) {
      if (err_ == REFUSED) put("needs_line", "GitHub refused the token: set a new one in the editor");
      else if (!err_.empty()) put("needs_line", "Couldn't read GitHub: " + err_);
      state(held || !err_.empty() ? feed::ERROR : feed::LOADING);
      return;
    }
    publish();
  }
  // the counts: GitHub's totals when read (rev / asg / mine >= 0; the lists hold the first SHOW only), else the lists'
  // pull to refresh: a round now (not while rate limited or refused: false, the chip just goes)
  bool can_refresh() const override { return true; }
  bool background_capable() const override { return true; }
  bool background() const { return github_link::has_token() && !notify_.empty(); }
  void background_start() override { bg_only_ = true, run(), bg_only_ = false; }
  bool refresh() override {
    if (user_.empty() || (hold_until_ && (int32_t) (hold_until_ - lv_tick_get()) > 0)) return false;
    if (!reading_ && q_.empty()) started_ = 0, run();  // a round already reading: that one is the refresh
    return true;
  }
  bool refreshing() const override { return (reading_ || !q_.empty()) && !listed_; }  // until the lists are in
  void put_lists(const std::vector<fw::gh::PR> &needs, const std::vector<fw::gh::PR> &mine, Totals tot = {}) {
    int rev = 0, asg = 0, fail = 0;
    for (const auto &p : needs) rev += !is(p.reason, "assigned"), asg += is(p.reason, "assigned"), fail += is(p.ci, "fail");
    if (tot.rev >= 0) rev = std::max(rev, tot.rev), asg = std::max(asg, tot.asg);
    const size_t nn = std::max(needs.size(), (size_t) (rev + asg)), mn = tot.mine >= 0 ? std::max(mine.size(), (size_t) tot.mine) : mine.size();
    int ok = 0, ch = 0, dr = 0, mf = 0;
    for (const auto &p : mine) ok += is(p.review, "approved"), ch += is(p.review, "changes"), dr += p.draft, mf += is(p.ci, "fail");
    state(feed::OK);
    put("needs_n", std::to_string(nn));
    put("needs_line", join({n_of(rev, "review", "reviews"), n_of(asg, "assigned", "assigned"), n_of(fail, "failing", "failing")}));
    put("mine_n", std::to_string(mn));
    put("mine_line", join({n_of(ok, "approved", "approved"), n_of(ch, "with changes asked", "with changes asked"), n_of(dr, "draft", "drafts"), n_of(mf, "failing", "failing")}));
    put("needs", rows(needs, false));
    put("mine", rows(mine, true));
    sel_found_ = false;
    if (!sel_.empty()) {
      const bool m = sel_[0] == 'm';
      const size_t i = (size_t) atoi(sel_.c_str() + 1);
      const auto &l = m ? mine : needs;
      if (i < l.size()) detail(l[i], m, [this](const char *k, const std::string &v) { put(k, v); }), sel_found_ = true;
    }
    put("card_value", std::to_string(mn));
    put("card_sub", "open");
    put("card_badge", std::to_string(nn));
  }
  void sample() override {
    const fw::gh::Data d = fw::gh::sample();
    put_lists(d.needs, d.mine);
    put("merged", R"([{"over":"hearth-ui · #84","title":"Light mode chart colours","end":"2h"},)"
                  R"({"over":"lantern · #405","title":"Retry the push channel after a timeout","end":"1d"},)"
                  R"({"over":"seedling · #1281","title":"Sunset table for 2027","end":"3d"}])");
  }

 private:
  struct Item {
    std::string repo, title, reason, review, sha, updated, ci = "none", author, branch, body;  // branch: "head → base"; body: the description's first lines (read on select)
    int n = 0, add = 0, del = 0, files = 0;
    bool draft = false, detailed = false, checked = false, body_read = false;
    double age_h = 0;
    std::vector<std::pair<std::string, std::string>> checks;  // name, pass | fail | pending | skipped
  };
  struct Task { std::string url; std::function<void(const std::string &)> got; std::string body; };  // body: a POST (GraphQL)
  static constexpr uint32_t REFRESH_MS = 10 * 60 * 1000, LIST_MS = 60 * 1000, DETAIL_MS = 15 * 1000, RETRY_MS = 20 * 1000,
                            BG_MS = 150 * 1000, BG_LOOK_MS = 30 * 1000;  // background: a round every 2.5 min, looked at every 30 s
  static constexpr size_t SHOW = 6;
  static constexpr const char *REFUSED = "GitHub refused the token";  // pull requests per list that get details
  std::string user_, reviews_, err_, sel_;  // sel_: the row github.select picked ("n2")
  bool sel_found_ = false;
  lv_timer_t *retry_ = nullptr, *bg_timer_ = nullptr;  // bg_timer_: background rounds (notifications)
  std::string notify_;  // the ticked events: assigned, review, approved, changes, ci_fail, merged (a comma list)
  bool bg_only_ = false;  // this run is a background look (spec::background_feeds, bg_timer_), not something showing it
  bool base_ = false;   // the first round after a start or a change only records what is there (no toasts)
  std::map<std::string, std::string> prev_reason_, prev_review_, prev_ci_;
  std::set<std::string> prev_mine_, prev_merged_;  // the one retry after a round with a failed read
  int total_ = 0;   // the last search's total_count
  Totals tot_;      // this round's totals (committed with the lists)
  bool have_ = false, reading_ = false, got_ = false, missed_ = false, listed_ = false;  // listed_: this round's searches are in  // missed_: a read failed this round  // got_: a search answered this round
  uint32_t started_ = 0, hold_until_ = 0, key_rev_ = 0, gen_ = 0, read_id_ = 0;  // gen_: moves on reset (a read open then is dropped)
  std::deque<Task> q_;
  std::vector<std::string> needs_, mine_;  // keys ("owner/repo#n") in the searches' order
  std::vector<Item> merged_;
  std::map<std::string, Item> items_;
  std::map<std::string, std::string> reason_;  // key -> review | assigned | both (this refresh)

  void reset() {  // a read still open is cancelled (its answer is never handled) so the new round starts at once
    if (reading_) fw::net::cancel(read_id_), reading_ = false;
    gen_++, tot_ = {}, base_ = false, q_.clear(), items_.clear(), needs_.clear(), mine_.clear(), merged_.clear(), have_ = false, started_ = 0, err_.clear();
  }
  static time_t iso(const char *s) {  // "2026-12-14T21:03:00Z" -> UTC seconds (no timegm on every libc)
    int y, mo, d, h, mi, se;
    if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se) != 6) return 0;
    y -= mo <= 2;
    const long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400, doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const long days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return (time_t) days * 86400 + h * 3600 + mi * 60 + se;
  }
  static double hours_since(const char *s) {
    const time_t t = iso(s), now = time(nullptr);
    return t && now > t ? (now - t) / 3600.0 : 0;
  }
  void ask(const std::string &url, std::function<void(const std::string &)> got) { q_.push_back({url, std::move(got)}); pump(); }
  void pump() {
    if (reading_ || q_.empty()) {
      if (!reading_ && q_.empty() && started_) {
        // a round with a failed read (no Wi-Fi yet at boot) never shows its half as the truth: what was shown stays (or
        // loading / the error), and it is tried again in RETRY_MS on its own timer, not at the feed's next 2-minute tick
        have_ = have_ || (got_ && !missed_);
        if (missed_ && !retry_) retry_ = lv_timer_create([](lv_timer_t *t) {
            Github *g = (Github *) lv_timer_get_user_data(t);
            lv_timer_delete(t), g->retry_ = nullptr, g->run();
          }, RETRY_MS, this);
        run();
      }
      return;
    }
    reading_ = true;
    auto done = [this, g = gen_](bool ok, const std::string &body, const std::string &why) {
      reading_ = false;
      if (g != gen_ || q_.empty()) { pump(); return; }  // a read from before a reset (a new token or user): its queue is gone
      const fw::net::Head &h = fw::net::head();
      if (h.status == 401) {  // the token was refused (revoked, expired): say so, try again in 10 minutes or when it changes
        hold_until_ = (lv_tick_get() + 600000) | 1, err_ = REFUSED, q_.clear(), have_ = false;
        run();
        return;
      }
      if (h.status == 403 || h.status == 429) {  // rate limited: hold until the reset, keep what was shown
        hold_until_ = (lv_tick_get() + (uint32_t) std::max<long>(60, h.reset_s > 0 ? std::min<long>(h.reset_s, 3600) : 600) * 1000) | 1;
        err_ = "rate limited", q_.clear();
        if (!items_.empty()) have_ = true;
        run();
        return;
      }
      Task t = std::move(q_.front());
      q_.pop_front();
      if (ok) {
        t.got(body), err_.clear();
        if (listed_ && have_) run();  // a row's details: shown as they arrive, not at the end of the round
      }
      else err_ = why.empty() ? "not reached" : why, missed_ = true;
      pump();
    };
    const Task &t = q_.front();
    read_id_ = t.body.empty() ? fw::net::get(t.url, done, fw::net::MAX_BODY, github_link::auth())
                              : fw::net::post(t.url, t.body, done, fw::net::MAX_BODY, github_link::auth());
  }
  // per: items asked for (a search answer carries each pull request's whole description: with private repositories a
  // page of 10 went past the read's limit, so only what the screen shows is asked for)
  void search(const std::string &q, int per, std::function<void(ArduinoJson::JsonArrayConst)> each) {
    ask("https://api.github.com/search/issues?per_page=" + std::to_string(per) + "&sort=updated&q=" + q, [this, each](const std::string &body) {
      ArduinoJson::JsonDocument f;
      ArduinoJson::JsonObject it = f["items"].add<ArduinoJson::JsonObject>();
      for (const char *k : {"number", "title", "draft", "created_at", "updated_at", "repository_url"}) it[k] = true;
      it["user"]["login"] = true;
      it["pull_request"]["merged_at"] = true;
      f["total_count"] = true;
      ArduinoJson::JsonDocument d;
      if (deserializeJson(d, body, ArduinoJson::DeserializationOption::Filter(f))) { err_ = "its answer could not be read"; return; }
      got_ = true, total_ = d["total_count"] | (int) d["items"].size();
      each(d["items"].as<ArduinoJson::JsonArrayConst>());
    });
  }
  static std::string repo_of(const char *url) {  // ".../repos/owner/name" -> "owner/name"
    const std::string u = url ? url : "";
    const size_t i = u.find("/repos/");
    return i == std::string::npos ? "" : u.substr(i + 7);
  }
  std::string take(ArduinoJson::JsonObjectConst x) {  // a search item into items_, its key
    Item &it = items_[repo_of(x["repository_url"]) + "#" + std::to_string((int) (x["number"] | 0))];
    const std::string upd = x["updated_at"] | "";
    if (upd != it.updated) it.detailed = false, it.checked = false;
    it.repo = repo_of(x["repository_url"]), it.n = x["number"] | 0, it.title = x["title"] | "", it.draft = x["draft"] | false;
    it.updated = upd, it.age_h = hours_since(x["created_at"] | ""), it.author = x["user"]["login"] | "";
    return it.repo + "#" + std::to_string(it.n);
  }
  void begin() {
    started_ = lv_tick_get() | 1, got_ = false, missed_ = false, listed_ = false;
    if (github_link::has_token()) { graphql(); return; }
    auto nv = std::make_shared<std::vector<std::string>>(), mv = std::make_shared<std::vector<std::string>>();
    auto rs = std::make_shared<std::map<std::string, std::string>>();
    const std::string u = user_;
    auto tt = std::make_shared<Totals>();
    // review requests: asked of you by name (user-review-requested), or of you or a team you are in (review-requested)
    search("is:pr+is:open+archived:false+" + std::string(reviews_ == "teams" ? "review-requested:" : "user-review-requested:") + u, SHOW, [this, nv, rs, tt](ArduinoJson::JsonArrayConst a) {
      tt->rev = total_;
      for (ArduinoJson::JsonObjectConst x : a) { const std::string k = take(x); nv->push_back(k), (*rs)[k] = "review"; }
    });
    search("is:pr+is:open+archived:false+assignee:" + u, SHOW, [this, nv, rs, tt](ArduinoJson::JsonArrayConst a) {
      tt->asg = total_;
      for (ArduinoJson::JsonObjectConst x : a) {
        const std::string k = take(x);
        if (rs->count(k)) (*rs)[k] = "both", tt->asg--; else nv->push_back(k), (*rs)[k] = "assigned";  // counted once
      }
    });
    search("is:pr+is:open+archived:false+author:" + u, SHOW, [this, mv, tt](ArduinoJson::JsonArrayConst a) {
      tt->mine = total_;
      for (ArduinoJson::JsonObjectConst x : a) mv->push_back(take(x));
    });
    search("is:pr+is:merged+author:" + u, 3, [this, nv, mv, rs, tt](ArduinoJson::JsonArrayConst a) {
      merged_.clear();
      for (ArduinoJson::JsonObjectConst x : a) {
        if (merged_.size() >= 3) break;
        Item m;
        m.repo = repo_of(x["repository_url"]), m.n = x["number"] | 0, m.title = x["title"] | "";
        m.age_h = hours_since(x["pull_request"]["merged_at"] | (x["updated_at"] | ""));
        merged_.push_back(m);
      }
      if (missed_) return;  // a search failed: the lists shown stay as they were (the retry reads them again)
      needs_ = *nv, mine_ = *mv, tot_ = *tt;
      for (auto &kv : *rs) items_[kv.first].reason = kv.second;
      details(needs_, false), details(mine_, true);
      listed_ = true, have_ = true;  // the lists are in: show them now; each row's details (checks, reviews) fill in as they come
      run();
    });
  }

  // With the token: GitHub's GraphQL API, ONE request for everything the screen shows (the three lists with each pull
  // request's size, draft, review decision and checks, and the merged rows), instead of ~35 REST reads. GraphQL needs a
  // token, so the keyless screen keeps the REST reads (begin()).
  static constexpr const char *GQL =
      "query($rq:String!,$as:String!,$au:String!,$mg:String!){"
      "rq:search(query:$rq,type:ISSUE,first:6){issueCount nodes{...P}}"
      "as:search(query:$as,type:ISSUE,first:6){issueCount nodes{...P}}"
      "au:search(query:$au,type:ISSUE,first:10){issueCount nodes{...P}}"
      "mg:search(query:$mg,type:ISSUE,first:3){nodes{...on PullRequest{number title mergedAt repository{nameWithOwner}}}}}"
      "fragment P on PullRequest{number title isDraft createdAt updatedAt additions deletions changedFiles reviewDecision "
      "headRefName baseRefName author{login} "
      "repository{nameWithOwner} commits(last:1){nodes{commit{statusCheckRollup{contexts(first:20){nodes{"
      "...on CheckRun{name status conclusion} ...on StatusContext{context state}}}}}}}}";
  void graphql() {
    const std::string u = user_, rv = reviews_ == "teams" ? "review-requested:" : "user-review-requested:";
    ArduinoJson::JsonDocument q;
    q["query"] = GQL;
    q["variables"]["rq"] = "is:pr is:open archived:false sort:updated-desc " + rv + u;
    q["variables"]["as"] = "is:pr is:open archived:false sort:updated-desc assignee:" + u;
    q["variables"]["au"] = "is:pr is:open archived:false sort:updated-desc author:" + u;
    q["variables"]["mg"] = "is:pr is:merged sort:updated-desc author:" + u;
    std::string body;
    serializeJson(q, body);
    q_.push_back({"https://api.github.com/graphql", [this](const std::string &b) { took(b); }, body});
    pump();
  }
  static std::string branch(const std::string &head, const std::string &base) {
    return head.empty() ? std::string() : base.empty() ? head : head + " \xE2\x86\x92 " + base;
  }
  static const char *check_word(const char *st, const char *co) {  // a CheckRun (status + conclusion) or a StatusContext (state)
    const std::string s = st ? st : "", c = co ? co : "";
    if (!c.empty() || s == "COMPLETED") return (c == "SUCCESS" || c == "NEUTRAL") ? "pass" : (c == "SKIPPED" || c == "STALE") ? "skipped" : "fail";
    if (s == "SUCCESS") return "pass";
    if (s == "FAILURE" || s == "ERROR") return "fail";
    return "pending";  // QUEUED, IN_PROGRESS, PENDING, EXPECTED ...
  }
  std::string node(ArduinoJson::JsonObjectConst x) {  // one pull request into items_, its key
    const std::string repo = x["repository"]["nameWithOwner"] | "";
    const int n = x["number"] | 0;
    Item &it = items_[repo + "#" + std::to_string(n)];
    it.repo = repo, it.n = n, it.title = x["title"] | "", it.draft = x["isDraft"] | false, it.updated = x["updatedAt"] | "";
    it.age_h = hours_since(x["createdAt"] | ""), it.add = x["additions"] | 0, it.del = x["deletions"] | 0, it.files = x["changedFiles"] | 0;
    it.author = x["author"]["login"] | "", it.branch = branch(x["headRefName"] | "", x["baseRefName"] | "");
    const std::string rd = x["reviewDecision"] | "";
    it.review = rd == "APPROVED" ? "approved" : rd == "CHANGES_REQUESTED" ? "changes" : "pending";
    it.checks.clear();
    bool fail = false, run = false;
    for (ArduinoJson::JsonObjectConst c : x["commits"]["nodes"][0]["commit"]["statusCheckRollup"]["contexts"]["nodes"].as<ArduinoJson::JsonArrayConst>()) {
      const char *w = c["context"].isNull() ? check_word(c["status"] | "", c["conclusion"] | "") : check_word(c["state"] | "", "");
      fail |= !strcmp(w, "fail"), run |= !strcmp(w, "pending");
      it.checks.push_back({c["context"].isNull() ? (c["name"] | "") : (c["context"] | ""), w});
    }
    it.ci = it.checks.empty() ? "none" : fail ? "fail" : run ? "pending" : "pass";
    it.detailed = it.checked = true;
    return it.repo + "#" + std::to_string(n);
  }
  void took(const std::string &body) {
    ArduinoJson::JsonDocument d;
    // a check sits 13 levels deep (data.rq.nodes[].commits.nodes[].commit.statusCheckRollup.contexts.nodes[]): past
    // ArduinoJson's default limit of 10
    if (deserializeJson(d, body, ArduinoJson::DeserializationOption::NestingLimit(16))) { err_ = "its answer could not be read", missed_ = true; return; }
    ArduinoJson::JsonObjectConst dt = d["data"];
    if (dt.isNull() || dt["rq"].isNull()) {
      err_ = d["errors"][0]["message"] | "its answer had no data";
      missed_ = true;
      return;
    }
    got_ = true;
    std::vector<std::string> nv, mv;
    std::map<std::string, std::string> rs;
    for (ArduinoJson::JsonObjectConst x : dt["rq"]["nodes"].as<ArduinoJson::JsonArrayConst>()) { const std::string k = node(x); nv.push_back(k), rs[k] = "review"; }
    Totals tt;
    tt.rev = dt["rq"]["issueCount"] | 0, tt.asg = dt["as"]["issueCount"] | 0, tt.mine = dt["au"]["issueCount"] | 0;
    for (ArduinoJson::JsonObjectConst x : dt["as"]["nodes"].as<ArduinoJson::JsonArrayConst>()) {
      const std::string k = node(x);
      if (rs.count(k)) rs[k] = "both", tt.asg--; else nv.push_back(k), rs[k] = "assigned";
    }
    for (ArduinoJson::JsonObjectConst x : dt["au"]["nodes"].as<ArduinoJson::JsonArrayConst>()) mv.push_back(node(x));
    merged_.clear();
    for (ArduinoJson::JsonObjectConst x : dt["mg"]["nodes"].as<ArduinoJson::JsonArrayConst>()) {
      if (merged_.size() >= 3) break;
      Item m;
      m.repo = x["repository"]["nameWithOwner"] | "", m.n = x["number"] | 0, m.title = x["title"] | "", m.age_h = hours_since(x["mergedAt"] | "");
      merged_.push_back(m);
    }
    needs_ = nv, mine_ = mv, tot_ = tt;
    for (auto &kv : rs) items_[kv.first].reason = kv.second;
    events(rs);
    listed_ = true, have_ = true;
    run();
  }
  // #249: what changed since the last round, as toasts for the ticked events (3 at most a round); the first round after
  // a start or a change of user, token or events only records the state
  bool ticked(const char *ev) const { return in_csv(notify_, ev); }
  static bool in_csv(const std::string &csv, const char *w) {
    for (size_t a = 0; a <= csv.size();) {
      size_t b = csv.find(',', a);
      if (b == std::string::npos) b = csv.size();
      if (csv.compare(a, b - a, w) == 0 && strlen(w) == b - a) return true;
      a = b + 1;
    }
    return false;
  }
  void events(const std::map<std::string, std::string> &rs) {
    std::vector<std::pair<std::string, std::string>> out;  // (key, what)
    auto said = [](const std::string &r, const char *a) { return r == a || r == "both"; };
    if (base_ && !notify_.empty()) {
      for (const auto &kv : rs) {
        const std::string &was = prev_reason_.count(kv.first) ? prev_reason_[kv.first] : std::string();
        if (ticked("review") && said(kv.second, "review") && !said(was, "review")) out.push_back({kv.first, "Review requested"});
        if (ticked("assigned") && said(kv.second, "assigned") && !said(was, "assigned")) out.push_back({kv.first, "Assigned to you"});
      }
      for (const std::string &k : mine_) {
        const Item &it = items_[k];
        const std::string rv = prev_review_.count(k) ? prev_review_[k] : "", ci = prev_ci_.count(k) ? prev_ci_[k] : "";
        if (ticked("approved") && it.review == "approved" && !rv.empty() && rv != "approved") out.push_back({k, "Approved"});
        if (ticked("changes") && it.review == "changes" && !rv.empty() && rv != "changes") out.push_back({k, "Changes requested"});
        if (ticked("ci_fail") && it.ci == "fail" && !ci.empty() && ci != "fail") out.push_back({k, "CI failed"});
      }
      for (const Item &m : merged_) {
        const std::string k = m.repo + "#" + std::to_string(m.n);
        if (ticked("merged") && !prev_merged_.count(k) && prev_mine_.count(k)) out.push_back({k, "Merged"});
      }
    }
    prev_reason_ = rs, prev_review_.clear(), prev_ci_.clear(), prev_mine_.clear(), prev_merged_.clear();
    for (const std::string &k : mine_) prev_review_[k] = items_[k].review, prev_ci_[k] = items_[k].ci, prev_mine_.insert(k);
    for (const Item &m : merged_) prev_merged_.insert(m.repo + "#" + std::to_string(m.n));
    base_ = true;
    for (size_t i = 0; i < out.size() && i < 3; i++) toast(out[i].first, out[i].second);
  }
  // one event's toast: what happened over the pull request ("lantern #412 · Add a quiet hours ..."); Open shows its
  // details on the GitHub screen
  void toast(const std::string &k, const std::string &what) {
    const auto it = items_.find(k);
    const size_t sl = k.find('/'), hs = k.find('#');
    const std::string name = sl == std::string::npos ? k : k.substr(sl + 1, hs == std::string::npos ? std::string::npos : hs - sl - 1);
    const std::string num = hs == std::string::npos ? "" : k.substr(hs);
    ArduinoJson::JsonDocument t;
    t["tone"] = what == "Approved" || what == "Merged" ? "ok" : what == "CI failed" ? "error" : what == "Changes requested" ? "warn" : "info";
    t["icon"] = "pr", t["title"] = what;
    t["body"] = name + " " + num + (it != items_.end() && !it->second.title.empty() ? " \xC2\xB7 " + it->second.title : std::string());
    const bool open = std::find(needs_.begin(), needs_.end(), k) != needs_.end() || std::find(mine_.begin(), mine_.end(), k) != mine_.end();
    if (open) t["action"] = "Open";
    dev::toast(t.as<fw::Props>(), open ? std::function<void()>([this, k] { show(k); }) : std::function<void()>());
  }
  void show(const std::string &k) {  // a toast's Open: the pull request's details on the GitHub screen
    std::string id;
    for (size_t i = 0; i < needs_.size(); i++) if (needs_[i] == k) id = "n" + std::to_string(i);
    for (size_t i = 0; id.empty() && i < mine_.size(); i++) if (mine_[i] == k) id = "m" + std::to_string(i);
    if (id.empty()) return;
    select(id);
    if (lv_obj_t *root = dev::first_root()) dev::go(root, "github?{\"view\":\"detail\"}");
  }
  // a pull request's description, read when its details open (not with every round: bodies can be long): the first
  // three lines of words, markdown marks and comments left out
  void describe(const std::string &id) {
    const std::vector<std::string> &l = id[0] == 'm' ? mine_ : needs_;
    const size_t i = (size_t) atoi(id.c_str() + 1);
    if (i >= l.size()) return;
    const std::string k = l[i];
    Item &it = items_[k];
    if (it.body_read) return;
    it.body_read = true;
    ask("https://api.github.com/repos/" + it.repo + "/pulls/" + std::to_string(it.n), [this, k](const std::string &body) {
      ArduinoJson::JsonDocument f;
      f["body"] = true;
      ArduinoJson::JsonDocument d;
      if (deserializeJson(d, body, ArduinoJson::DeserializationOption::Filter(f))) return;
      const std::string b = first_lines(d["body"] | "", 3);
      items_[k].body = b.empty() ? "No description." : b;
      run();
    });
  }
  static std::string first_lines(const std::string &md, int n) {
    std::string out;
    bool comment = false, fence = false;
    size_t a = 0;
    while (a <= md.size() && n > 0) {
      size_t b = md.find('\n', a);
      if (b == std::string::npos) b = md.size();
      std::string ln = md.substr(a, b - a);
      a = b + 1;
      if (!ln.empty() && ln.back() == '\r') ln.pop_back();
      if (ln.find("<!--") != std::string::npos) comment = ln.find("-->") == std::string::npos;
      else if (comment) { if (ln.find("-->") != std::string::npos) comment = false; continue; }
      else if (ln.rfind("```", 0) == 0) { fence = !fence; continue; }
      if (comment || fence || ln.find("<!--") != std::string::npos || ln.rfind("|", 0) == 0) continue;
      size_t s0 = ln.find_first_not_of(" \t#>*-");
      if (s0 == std::string::npos) continue;
      ln = ln.substr(s0);
      std::string t;
      for (char c : ln) if (c != '`' && c != '*') t += c;  // inline code and bold marks
      if (t.empty()) continue;
      out += (out.empty() ? "" : " ") + t, n--;
    }
    if (out.size() > 400) {  // enough for three lines; cut on a character, not inside one
      size_t e = 400;
      while (e && ((unsigned char) out[e] & 0xC0) == 0x80) e--;
      out.resize(e);
    }
    return out;
  }
  void details(const std::vector<std::string> &keys, bool mine) {
    for (size_t i = 0; i < keys.size() && i < SHOW; i++) {
      const std::string k = keys[i];
      Item &it = items_[k];
      const std::string base = "https://api.github.com/repos/" + it.repo;
      if (!it.detailed) ask(base + "/pulls/" + std::to_string(it.n), [this, k](const std::string &body) {
          ArduinoJson::JsonDocument f;
          f["head"]["sha"] = true, f["head"]["ref"] = true, f["base"]["ref"] = true, f["additions"] = true, f["deletions"] = true, f["draft"] = true;
          f["changed_files"] = true;
          ArduinoJson::JsonDocument d;
          if (deserializeJson(d, body, ArduinoJson::DeserializationOption::Filter(f))) return;
          Item &x = items_[k];
          x.sha = d["head"]["sha"] | "", x.add = d["additions"] | 0, x.del = d["deletions"] | 0, x.draft = d["draft"] | x.draft, x.detailed = true;
          x.files = d["changed_files"] | 0, x.branch = branch(d["head"]["ref"] | "", d["base"]["ref"] | "");
          x.checked = false;
          checks(k);
        });
      else if (!it.checked || it.ci == "pending") checks(k);
      if (mine && !it.detailed) ask(base + "/pulls/" + std::to_string(it.n) + "/reviews?per_page=50", [this, k](const std::string &body) {
          ArduinoJson::JsonDocument f;
          f[0]["state"] = true, f[0]["user"]["login"] = true;
          ArduinoJson::JsonDocument d;
          if (deserializeJson(d, body, ArduinoJson::DeserializationOption::Filter(f))) return;
          std::map<std::string, std::string> last;  // each reviewer's last say
          for (ArduinoJson::JsonObjectConst r : d.as<ArduinoJson::JsonArrayConst>()) {
            const std::string st = r["state"] | "";
            if (st == "APPROVED" || st == "CHANGES_REQUESTED") last[r["user"]["login"] | ""] = st;
          }
          std::string rv = "pending";
          for (auto &kv : last) { if (kv.second == "CHANGES_REQUESTED") { rv = "changes"; break; } rv = "approved"; }
          items_[k].review = rv;
        });
    }
  }
  void checks(const std::string &k) {
    Item &it = items_[k];
    if (it.sha.empty()) return;
    ask("https://api.github.com/repos/" + it.repo + "/commits/" + it.sha + "/check-runs?per_page=20", [this, k](const std::string &body) {
      ArduinoJson::JsonDocument f;
      f["check_runs"][0]["name"] = true, f["check_runs"][0]["status"] = true, f["check_runs"][0]["conclusion"] = true;
      ArduinoJson::JsonDocument d;
      if (deserializeJson(d, body, ArduinoJson::DeserializationOption::Filter(f))) return;
      Item &x = items_[k];
      x.checks.clear();
      bool fail = false, run = false;
      for (ArduinoJson::JsonObjectConst c : d["check_runs"].as<ArduinoJson::JsonArrayConst>()) {
        const std::string st = c["status"] | "", co = c["conclusion"] | "";
        const char *s = st != "completed" ? "pending" : (co == "success" || co == "neutral") ? "pass" : co == "skipped" ? "skipped" : "fail";
        fail |= !strcmp(s, "fail"), run |= !strcmp(s, "pending");
        x.checks.push_back({c["name"] | "", s});
      }
      x.ci = x.checks.empty() ? "none" : fail ? "fail" : run ? "pending" : "pass", x.checked = true;
    });
  }
  // the same words and rows as the sample, from what was read
  void publish() {
    std::vector<fw::gh::PR> nd, mn;
    auto pr = [&](const std::string &k) {
      const Item &x = items_[k];
      fw::gh::PR p{k.c_str(), x.repo.c_str(), x.n, x.title.c_str(), x.reason.c_str(), x.review.empty() ? "pending" : x.review.c_str(),
                   x.ci.c_str(), x.author.c_str(), x.branch.c_str(), x.body.c_str(), x.draft, x.add, x.del, x.files, x.age_h, {}};
      for (const auto &c : x.checks) p.checks.push_back({c.first.c_str(), c.second.c_str()});
      return p;
    };
    for (const auto &k : needs_) nd.push_back(pr(k));
    for (const auto &k : mine_) mn.push_back(pr(k));
    put_lists(nd, mn, tot_);
    ArduinoJson::JsonDocument m;
    ArduinoJson::JsonArray ma = m.to<ArduinoJson::JsonArray>();
    for (const Item &x : merged_) {
      ArduinoJson::JsonObject r = ma.add<ArduinoJson::JsonObject>();
      const size_t sl = x.repo.find('/');
      r["over"] = (sl == std::string::npos ? x.repo : x.repo.substr(sl + 1)) + " \xC2\xB7 #" + std::to_string(x.n), r["title"] = x.title, r["end"] = age(x.age_h);
    }
    std::string ms;
    serializeJson(m, ms);
    put("merged", ms);
  }
};
Github F;
}  // namespace
// the screen's parts of core/device.h (github_link, github_source::select live there, so a build without this screen
// links): a new token starts a round at once; github.select picks a row
[[maybe_unused]] const bool hooked = (github_link::on_change([] { F.run(); }), github_source::on_select([](const std::string &id) { return F.select(id); }), true);
}  // namespace fw::dev::github_source
