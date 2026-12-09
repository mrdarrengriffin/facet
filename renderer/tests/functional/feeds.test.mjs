// Feeds (core/feed.h, CONTRACT.md C51a): every feed on the Feed base. Its fields as sources/sources.json lists them
// (required / optional), its sample words (one sample round each), and Home Assistant dropping and coming back: the
// screen shows the base's words (Offline: the host says Home Assistant is not reached), then the feed refreshes (the weather asks its forecast again). Home
// Assistant is faked (tools/functional.mjs FakeHA); W is NOT a real entity.
import fs from 'node:fs';

const SRC = JSON.parse(fs.readFileSync(new URL('../../sources/sources.json', import.meta.url))).feeds;
const W = 'weather.test_home';
const lab = (t, cmd) => JSON.parse(t.b.str(cmd, (c) => t.b.str('', (a) => t.b.m.UTF8ToString(t.b.m._fw_lab(t.b.stage, c, a)))));
const asks = (t) => JSON.parse(t.b.m.UTF8ToString(t.b.m._fw_ha_asks()) || '[]');  // the asks sent since the last call

export default {
  id: 'feeds', family: 'device', about: 'Every feed on the Feed base: fields = sources.json, sample words, Offline and back.',
  tests: [
    { name: 'every feed: its fields are sources.json\'s (required / optional), and its sample puts sample words', async run(t) {
      await t.mount('spec', { screen: 'weather', source: 'sample' });
      const feeds = lab(t, 'feeds');
      t.ok(feeds.length >= 6, `${feeds.length} feeds`);
      for (const f of feeds) {
        const want = SRC[f.entity];
        t.ok(want, `${f.entity} is in sources.json feeds`);
        if (!want) continue;
        t.eq(f.fields.filter((x) => x.required).map((x) => x.name), want.required, `${f.entity} required`);
        t.eq(f.fields.filter((x) => !x.required).map((x) => x.name), want.optional, `${f.entity} optional`);
        t.ok(f.samples.length > 0, `${f.entity}: ${f.samples.length} sample words`);
      }
      t.eq(Object.keys(SRC).sort(), feeds.map((f) => f.entity).sort(), 'no feed in sources.json that the code does not have');
    } },
    { name: 'Home Assistant drops: the base\'s words (Offline); it comes back: the feed refreshes and asks again', async run(t) {
      t.ha.s[W] = { '': 'cloudy', temperature: '10.2' };
      await t.mount('spec', { screen: 'weather', source: 'ha', weather: W });
      t.has(t.texts(), /^10°$/, 'the weather now');
      t.eq(asks(t).length, 2, 'the forecast asked (hourly + daily), never answered');
      t.ha.disconnect();
      t.has(t.texts(), /^offline$/i, 'Offline (feed::words) while Home Assistant is away');
      t.has(t.texts(), /^--°$/, 'the temperature its placeholder');
      t.ha.reconnect();
      t.has(t.texts(), /^10°$/, 'the weather back');
      const again = asks(t);
      t.eq(again.map((a) => a.data.type).sort(), ['daily', 'hourly'], 'the forecast asked again on the way back (the first asks died with the link)');
    } },
    { name: 'a burst of changes of what a feed reads: at most one round a second (the first on the next pass, the rest at the end of it)', async run(t) {
      const CAL = 'calendar.test_bins';
      t.ha.s[CAL] = { '': 'off', friendly_name: 'Bins', message: 'Green Bin', start_time: '2030-01-07 00:00:00', _platform: 'waste_collection_schedule' };
      t.ha.answers = true;
      await t.device({ v: 2, rev: 9, start: 'h', pages: [
        { id: 'h', kind: 'home', name: 'Test', cards: [{ t: 'page', page: 'bins', size: 'm' }] }, { id: 'bins', kind: 'bins', params: {} }] });
      t.b.spec('act', { do: 'ha.connect', url: 'http://ha.test:8123', token: 'abcdefgh1234' }); t.b.tick(8); t.b.settle(600);
      t.show('bins'); t.b.settle(400);
      for (let i = 0; i < 2; i++) { t.wait(61000); t.b.tick(8); t.ha.push(); t.b.settle(400); }
      const rounds = () => t.b.test('feed_rounds', 'panel.bins');
      t.ok(t.ha.wants().some(([e]) => e === CAL), 'the feed reads the calendar live');
      const before = rounds();
      t.ha.s[CAL].message = 'Bin 0'; t.ha.push(CAL); t.b.tick(2);
      t.eq(rounds() - before, 1, 'the first change after a quiet second: a round on the next timer pass');
      for (let i = 1; i <= 50; i++) { t.ha.s[CAL].message = `Bin ${i}`; t.ha.push(CAL); t.wait(40); }  // 50 changes in 2 s
      t.wait(1100);
      const n = rounds() - before;
      t.ok(n >= 2 && n <= 4, `51 changes over 2 s: ${n} rounds (the first, one a second, the last's), not 51 (one each before #140)`);
      t.has(t.texts(), /^bin 50$/i, 'the last change shows (the burst\'s last round reads the store as it is then)');
    } },
  ],
};
