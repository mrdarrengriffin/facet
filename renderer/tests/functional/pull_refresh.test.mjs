// Pull to refresh (core/atoms.h pull_refresh, #247) on the GitHub screen (core/github_source.cpp refresh): a pull down
// from the top past the mark and let go reads again at once; a short pull or a scroll does not. The fake web
// (tools/lib/fakeha.mjs FakeWeb): never the real GitHub.
const GH = /^https:\/\/api\.github\.com\//;
const empty = { total_count: 0, items: [] };
async function open(t) { t.web.serve(GH, empty); await t.mount('spec', { screen: 'github', source: 'github', user: 'octo' }); t.wait(2000); return t; }
const reads = (t) => t.web.asked.filter((u) => GH.test(u)).length;

export default {
  id: 'pull_refresh', family: 'device', about: 'Pull down on the GitHub screen and let go: it reads GitHub again.',
  tests: [
    { name: 'a pull past the mark, let go: GitHub is read again at once', async run(t) {
      await open(t);
      const n = reads(t);
      t.drag('need you', { by: [0, 360] });
      t.wait(1000);
      t.ok(reads(t) > n, `read again (${n} -> ${reads(t)})`);
    } },
    { name: 'a short pull does not refresh', async run(t) {
      await open(t);
      const n = reads(t);
      t.drag('need you', { by: [0, 40] });
      t.wait(1000);
      t.eq(reads(t), n, 'no new read');
    } },
    { name: 'a scroll up does not refresh', async run(t) {
      await open(t);
      const n = reads(t);
      t.drag('need you', { by: [0, -200] });
      t.wait(1000);
      t.eq(reads(t), n, 'no new read');
    } },
  ],
};
