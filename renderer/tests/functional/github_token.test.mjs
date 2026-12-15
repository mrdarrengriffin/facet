// The GitHub screen's optional token (core/device.h github_link, action github.connect): every read of the feed carries
// it as its Authorization once set (core/net.h auth), none without it; a refused token says so; "" removes it. The
// fake web (tools/lib/fakeha.mjs FakeWeb): never the real GitHub.
const GH = /^https:\/\/api\.github\.com\//;
const TOKEN = 'github_pat_test0000abcd';
const act = (t, a) => { const r = JSON.parse(t.b.spec('act', a) || '{}'); t.b.tick(4); return r; };
const empty = { total_count: 0, items: [] };
async function open(t) { t.web.serve(GH, empty); await t.mount('spec', { screen: 'github', source: 'github', user: 'octo' }); t.wait(2000); return t; }
const since = (t, n) => t.web.auth.slice(n);

export default {
  id: 'github_token', family: 'device', about: 'The GitHub feed sends the optional token with its reads, and only then.',
  tests: [
    { name: 'no token: the reads go without an Authorization', async run(t) {
      await open(t);
      t.ok(t.web.asked.some((u) => GH.test(u)), 'the feed read GitHub');
      t.eq(t.web.auth.filter(Boolean).length, 0, 'no Authorization on any read');
    } },
    { name: 'a token set: the feed starts over and every read carries it; "" removes it', async run(t) {
      await open(t);
      let n = t.web.auth.length;
      const r = act(t, { do: 'github.connect', token: TOKEN });
      t.ok(r.ok, `github.connect: ${r.why}`);
      t.wait(2000);
      const withTok = since(t, n);
      t.ok(withTok.length > 0, 'read again at once (not after the 10-minute round)');
      t.ok(withTok.every((a) => a === `Bearer ${TOKEN}`), `every read: Bearer <token> (${[...new Set(withTok)].map((a) => a.slice(0, 12)).join(', ')})`);
      n = t.web.auth.length;
      act(t, { do: 'github.connect', token: '' }); t.wait(2000);
      t.ok(since(t, n).length > 0 && since(t, n).every((a) => a === ''), 'removed: reads go without it again');
    } },
    { name: 'a token GitHub refuses (401): the screen says so, no rate-limit loop', async run(t) {
      await open(t);
      t.web.rule(GH, { why: 'the site answered 401', status: 401 });
      const n = t.web.asked.length;
      act(t, { do: 'github.connect', token: TOKEN });
      t.wait(3000);
      t.ok(t.texts().some((s) => s.includes('refused the token')), `the screen says GitHub refused the token (${t.texts().join(' / ')})`);
      t.eq(t.web.asked.length - n, 1, 'one read, then it waits');
    } },
    { name: 'a token set while a read is open: that read is dropped when it ends, no crash, the new round runs', async run(t) {
      t.web.hang(GH);
      await t.mount('spec', { screen: 'github', source: 'github', user: 'octo' }); t.wait(500);
      t.ok(t.web.asked.length >= 1, 'a read is open');
      t.web.serve(GH, empty);
      const n = t.web.auth.length;
      act(t, { do: 'github.connect', token: TOKEN });
      t.wait(16000);  // the open read times out (core/net.h TIMEOUT_MS) after its queue was reset
      t.ok(since(t, n).some((a) => a === `Bearer ${TOKEN}`), 'the new round read with the token');
      t.ok(t.texts().some((s) => s === 'need you'), 'the screen is still there');
    } },
    { name: 'nothing read (an answer past the limit): the screen says why, not an empty list', async run(t) {
      t.web.serve(GH, JSON.stringify({ total_count: 1, items: [{ number: 1, title: 'x', body: 'y'.repeat(140 * 1024) }] }));
      await t.mount('spec', { screen: 'github', source: 'github', user: 'octo' }); t.wait(2000);
      t.ok(t.texts().some((s) => s.startsWith("Couldn't read GitHub")), `says it couldn't read GitHub (${t.texts().join(' / ').slice(0, 200)})`);
      t.ok(t.web.asked.every((u) => !/per_page=10&/.test(u)), 'asks only for what it shows (no page of 10)');
    } },
    { name: 'a round that read nothing (no web yet at boot) is tried again within minutes, not after 10', async run(t) {
      t.web.status(GH, 'no web access on this build');
      await t.mount('spec', { screen: 'github', source: 'github', user: 'octo' }); t.wait(2000);
      t.web.serve(GH, empty);
      const n = t.web.asked.length;
      t.wait(3 * 60000);
      t.ok(t.web.asked.length > n, 'read again');
      t.ok(!t.texts().some((s) => s.startsWith("Couldn't read GitHub")), 'and the error went');
    } },
    { name: 'one search failed (DNS not up yet), the others answered: tried again within minutes', async run(t) {
      t.web.serve(GH, empty);
      t.web.status(/review-requested/, "couldn't reach the site");
      await t.mount('spec', { screen: 'github', source: 'github', user: 'octo' }); t.wait(2000);
      t.web.serve(/review-requested/, empty);
      const n = t.web.asked.filter((u) => /review-requested/.test(u)).length;
      t.wait(3 * 60000);
      t.ok(t.web.asked.filter((u) => /review-requested/.test(u)).length > n, 'the failed search was read again');
    } },
    { name: 'counts are GitHub\'s totals, not the rows shown (9 open, 6 rows)', async run(t) {
      const items = (n, repo) => Array.from({ length: n }, (_, i) => ({ number: i + 1, title: `PR ${i + 1}`, draft: false, created_at: '2026-12-01T00:00:00Z', updated_at: '2026-12-01T00:00:00Z', repository_url: `https://api.github.com/repos/o/${repo}` }));
      t.web.serve(GH, empty);
      t.web.serve(/author:octo/, { total_count: 9, items: items(6, 'mine') });
      t.web.serve(/review-requested/, { total_count: 8, items: items(6, 'rev') });
      await t.mount('spec', { screen: 'github', source: 'github', user: 'octo' }); t.wait(2000);
      t.ok(t.texts().includes('8'), `needs: 8 (${t.texts().slice(0, 8).join(' / ')})`);
    } },
    { name: 'the lists show once the searches are in, before each row\'s details answer', async run(t) {
      const it = { number: 5, title: 'Row before details', draft: false, created_at: '2026-12-01T00:00:00Z', updated_at: '2026-12-01T00:00:00Z', repository_url: 'https://api.github.com/repos/o/r' };
      t.web.serve(GH, empty);
      t.web.serve(/review-requested/, { total_count: 1, items: [it] });
      t.web.hang(/\/pulls\//);
      await t.mount('spec', { screen: 'github', source: 'github', user: 'octo' }); t.wait(2000);
      t.ok(t.texts().some((x) => x.includes('Row before details')), `the row shows while its details are out (${t.texts().slice(0, 8).join(' / ')})`);
    } },
    { name: 'a bad token is refused by the action check, never stored', async run(t) {
      await open(t);
      const r = act(t, { do: 'github.connect', token: 'not a token"' });
      t.ok(!r.ok, 'refused');
      const n = t.web.auth.length;
      t.wait(2000);
      t.eq(since(t, n).filter(Boolean).length, 0, 'still no Authorization');
    } },
  ],
};
