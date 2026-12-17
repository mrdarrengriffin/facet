// GitHub notifications (#249, core/github_source.cpp events; spec param notify, type flags): with a token and events
// ticked the feed reads in the background (the GitHub screen never opened: spec::background_feeds at mount) and shows a
// toast per new event that is ticked; the first round only records; no token = no background reads.
// The fake web (tools/lib/fakeha.mjs FakeWeb): never the real GitHub.
const GH = /^https:\/\/api\.github\.com\//, GQL = 'https://api.github.com/graphql';
const pr = (n, o = {}) => ({ number: n, title: o.title ?? `PR ${n}`, isDraft: false, createdAt: '2026-12-10T00:00:00Z', updatedAt: '2026-12-14T00:00:00Z',
  additions: 1, deletions: 1, changedFiles: 1, headRefName: 'x', baseRefName: 'main', author: { login: 'me' }, reviewDecision: o.review ?? null,
  repository: { nameWithOwner: 'o/lantern' }, commits: { nodes: [{ commit: { statusCheckRollup: { contexts: { nodes: o.checks ?? [] } } } }] } });
const ans = ({ rq = [], au = [] } = {}) => ({ data: { rq: { issueCount: rq.length, nodes: rq }, as: { issueCount: 0, nodes: [] }, au: { issueCount: au.length, nodes: au }, mg: { nodes: [] } } });
const act = (t, a) => { const r = JSON.parse(t.b.spec('act', a) || '{}'); t.b.tick(4); return r; };
async function panel(t, notify, first) {
  t.web.serve(GH, { total_count: 0, items: [] }); t.web.serve(GQL, first);
  await t.device({ v: 2, rev: 9, start: 'h', pages: [{ id: 'h', kind: 'home', name: 'Home', cards: [] },
    { id: 'github', kind: 'github', params: { source: 'github', user: 'octo', notify } }] });
  t.wait(500);
  return t;
}
const later = (t) => t.wait(160000);  // past BG_MS (2.5 min)
// the texts seen at any moment over ms (a toast stays a few seconds): every text that showed, once
const watch = (t, ms) => { const seen = new Set(); for (let w = 0; w < ms; w += 1000) { t.wait(1000); for (const x of t.texts()) seen.add(x); } return [...seen]; };
const posts = (t) => t.web.bodies.filter(Boolean).length;

export default {
  id: 'github_notify', family: 'screens', about: 'GitHub events as toasts, read in the background with a token.',
  tests: [
    { name: 'a new review request: one toast, the GitHub screen never opened; the first round only records', async run(t) {
      await panel(t, 'review,approved', ans({ rq: [pr(1, { title: 'Old one' })] }));
      act(t, { do: 'github.connect', token: 'github_pat_test0000abcd' }); t.wait(3000);
      t.ok(posts(t) >= 1, 'read in the background');
      t.ok(!watch(t, 5000).some((s) => /Review requested/.test(s)), 'no toast for what was already there');
      t.web.serve(GQL, ans({ rq: [pr(1, { title: 'Old one' }), pr(412, { title: 'Add a quiet hours schedule' })] }));
      const x = watch(t, 160000);
      t.ok(x.some((s) => /Review requested/.test(s)), `a toast: ${x.filter((s) => /review|lantern/i.test(s)).join(' / ')}`);
      t.ok(x.some((s) => /lantern #412/.test(s)), 'which pull request');
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'the toast\'s Open shows that pull request\'s details', async run(t) {
      await panel(t, 'review', ans({ rq: [pr(1)] }));
      act(t, { do: 'github.connect', token: 'github_pat_test0000abcd' }); t.wait(3000);
      t.web.serve(GQL, ans({ rq: [pr(1), pr(412, { title: 'Add a quiet hours schedule' })] }));
      for (let w = 0; w < 170000 && !t.texts().some((x) => /^open$/i.test(x)); w += 500) t.wait(500);
      t.tap(/^open$/i); t.wait(1500);
      const x = t.objs().map((o) => o.text).filter(Boolean);
      t.ok(x.includes('Add a quiet hours schedule') && x.some((s) => /scan to open/i.test(s)), `the details (${x.slice(0, 10).join(' / ')})`);
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'your pull request approved and its CI failing: toasts for the ticked one only', async run(t) {
      await panel(t, 'approved', ans({ au: [pr(7, { title: 'Mine', checks: [{ name: 'b', status: 'COMPLETED', conclusion: 'SUCCESS' }] })] }));
      act(t, { do: 'github.connect', token: 'github_pat_test0000abcd' }); t.wait(3000);
      t.web.serve(GQL, ans({ au: [pr(7, { title: 'Mine', review: 'APPROVED', checks: [{ name: 'b', status: 'COMPLETED', conclusion: 'FAILURE' }] })] }));
      const x = watch(t, 160000);
      t.ok(x.some((s) => /^Approved$/.test(s)), 'approved: ticked, a toast');
      t.ok(!x.some((s) => /CI failed/.test(s)), 'CI failed: not ticked, none');
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'no token: no background reads', async run(t) {
      await panel(t, 'review', ans());
      later(t);
      t.eq(t.web.asked.length, 0, 'GitHub never read');
    } },
    { name: 'a token but nothing ticked: no background reads', async run(t) {
      await panel(t, '', ans());
      act(t, { do: 'github.connect', token: 'github_pat_test0000abcd' });
      const n = t.web.asked.length;  // the token's own round (asked for)
      later(t);
      t.eq(t.web.asked.length - n, 0, 'nothing more read');
      act(t, { do: 'github.connect', token: '' });
    } },
  ],
};
