#pragma once
// The Feed base (CONTRACT.md C51, "Feeds"): one class every feed adapter is built on, so a feed's skeleton is written
// once. A feed is a reserved local entity in the HA store ("panel.weather", core/ha.h on_local) whose fields screens
// bind to; the adapter says only how to fill them. The base owns:
//   rounds     run(): the feed's settings (the spec's "feeds", ha::feed_config) read and compared with the last round,
//              then the one hook fill(). A round runs when a bind first reads the feed, every `every_ms` while something
//              reads it (ha::watched), when the settings change, and when an entity it reads changes (reads()), which
//              is also how it refreshes when Home Assistant comes back (back(): one of them was unavailable, now is not);
//              changes of what it reads run at most one round a second (COALESCE_MS: the first at once, a burst's
//              rest as one round at the end of that second)
//   state      "" = ok | loading | error | empty | missing | unavailable, put with state(); the words a screen shows
//              for a state that is not ok are words() (one place: the same "Loading" / "Offline" / "Nothing yet" /
//              "Not found" / "Unavailable" on every screen). error = the source cannot be reached or is not set up
//              (Home Assistant itself); missing = the entity it reads is not in Home Assistant (the host's empty state);
//              unavailable = the entity is there but has no state now (unavailable / unknown). of(): an entity's state
//              as one of these (an adapter's one test of the entity it reads)
//   fields     declared once (name, required, placeholder): put() takes only a declared field; after a round, a field
//              the round did not put gets its placeholder (an optional field the source cannot fill: "" hides it, the
//              component shows what is left), and a required field missing from an ok round turns the feed to error
//   sample     sample(): the sample adapter's data, the one place it lives per feed; fill() calls it for source
//              "sample". The words it puts are the feed's sample words (samples(), the leak rule: a screen on real data
//              never shows one)
#include <functional>
#include <set>
#include <string>
#include <vector>
#include "ArduinoJson.h"

namespace fw::feed {
enum State { OK, LOADING, ERROR, EMPTY, MISSING, UNAVAILABLE };
const char *state_id(State s);  // "ok" | "loading" | "error" | "empty" | "missing" | "unavailable"
const char *words(State s);     // the screen's words: "" | "Loading" | "Offline" | "Nothing yet" | "Not found" | "Unavailable"
// an entity's state (nullptr = not answered yet): LOADING; the host says Home Assistant is not reached (ha::offline):
// ERROR; "" (no such entity): MISSING; unavailable / unknown: UNAVAILABLE; anything else OK
State of(const std::string *st);

struct Field {
  const char *name;
  bool required;
  const char *none;  // what it shows when a round did not fill it ("" = hidden; nullptr = it keeps its last value: a
                     // control's position the source did not report this time)
};

class Feed {
 public:
  Feed(const char *entity, uint32_t every_ms, const char *source, std::vector<Field> fields);
  virtual ~Feed() = default;
  void run();  // one round (the base calls it; an adapter calls it after an answer it waited for)
  const char *entity() const { return entity_; }
  const std::set<std::string> &samples() const { return samples_; }  // the words the last sample round put (the leak rule)
  const std::vector<Field> &fields() const { return fields_; }
  uint32_t every_ms() const { return every_ms_; }
  const char *default_source() const { return default_source_; }
  // pull to refresh (#247, atoms.h pull_refresh): a feed that can read again on demand opts in (can_refresh), starts a
  // read now (refresh: false = it can't now, e.g. rate limited) and says while it is reading (refreshing)
  virtual bool can_refresh() const { return false; }
  // a feed that may read with nothing on screen showing it (the GitHub feed's notifications): the panel gives it its
  // deck page's settings once the deck is up (spec::background_feeds) and runs it once; fill() decides the rest
  virtual bool background_capable() const { return false; }
  virtual void background_start() { run(); }  // that one round (the feed tells it from a round something asked for)
  virtual bool refresh() { return false; }
  virtual bool refreshing() const { return false; }
  void sample_round();  // sample() once (the lab: the sample words without a screen); the next run() puts the real data
  std::string json();   // {entity, every_ms, source, fields: [{name, required, none}], samples: [...]} (lab "feeds", schema)
  uint32_t put_rounds() const { return put_rounds_; }  // rounds run for changes of what it reads (a test counts a burst's)
  static constexpr uint32_t COALESCE_MS = 1000;  // rounds from changes of what it reads: at most one per this

 protected:
  virtual void fill() = 0;    // put the fields for the settings now (called by run())
  virtual void sample() = 0;  // the sample data: put every field from the feed's one sample
  // for fill()
  void put(const char *field, const std::string &v);
  void state(State s);
  const ArduinoJson::JsonDocument &cfg() const { return cfg_; }  // this round's settings ({} = none)
  std::string source() const { return cfg_["source"] | default_source_; }
  bool changed() const { return changed_; }  // the settings differ from the last round's
  bool back() const { return back_; }        // an entity it reads came back from unavailable (HA reconnected)
  // the entity / attribute pairs it reads now (ha::want: live); a change of one runs a round; {} = none
  void reads(const std::vector<std::pair<std::string, std::string>> &pairs);

 private:
  friend void on_put(const std::string &, const std::string &, const std::string &);
  const char *entity_, *default_source_;
  uint32_t every_ms_;
  std::vector<Field> fields_;
  ArduinoJson::JsonDocument cfg_;
  std::string cfg_seen_ = "\x01";  // never a config: the first round is a change
  std::vector<std::pair<std::string, std::string>> reads_;
  std::set<std::string> put_now_, samples_, down_;  // down_: the entities it reads that are unavailable now
  bool changed_ = false, back_ = false, back_next_ = false, in_round_ = false, in_sample_ = false, pend_ = false;
  void *tick_ = nullptr, *pend_tick_ = nullptr;  // the poll timer; the burst's one round (burst())
  uint32_t put_at_ = 0, put_rounds_ = 0;           // the last round from a change (lv tick, 0 = none); how many
  void burst();      // a change of what it reads: a round now, or one at the end of this second
  void put_round();
};

const std::vector<Feed *> &all();  // every feed (the leak rule, the schema)
Feed *find(const std::string &entity);  // nullptr = no such feed
}  // namespace fw::feed
