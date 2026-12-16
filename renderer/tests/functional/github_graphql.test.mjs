// The GitHub feed with a token (core/github_source.cpp graphql): ONE GraphQL POST for everything the screen shows; the
// lists, counts and checks come from its answer. Review requests: only you by name (default) or you and your teams.
// The fake web (tools/lib/fakeha.mjs FakeWeb): never the real GitHub.
const GH = /^https:\/\/api\.github\.com\//, GQL = 'https://api.github.com/graphql';
const pr = (n, o = {}) => ({ number: n, title: o.title ?? `PR ${n}`, isDraft: !!o.draft, createdAt: '2026-12-10T00:00:00Z', updatedAt: '2026-12-14T00:00:00Z',
  additions: 12, deletions: 3, changedFiles: 4, headRefName: `feature-${n}`, baseRefName: 'main', author: { login: 'ada' },
  reviewDecision: o.review ?? null, repository: { nameWithOwner: o.repo ?? 'o/r' },
  commits: { nodes: [{ commit: { statusCheckRollup: { contexts: { nodes: o.checks ?? [{ name: 'build', status: 'COMPLETED', conclusion: 'SUCCESS' }] } } } }] } });
const answer = { data: {
  rq: { issueCount: 8, nodes: [pr(1, { title: 'Review me please' }), pr(2)] },
  as: { issueCount: 1, nodes: [pr(3, { checks: [{ name: 'test', status: 'COMPLETED', conclusion: 'FAILURE' }] })] },
  au: { issueCount: 9, nodes: [pr(4, { title: 'My own change', review: 'APPROVED' })] },
  mg: { nodes: [{ number: 9, title: 'Merged one', mergedAt: '2026-12-14T00:00:00Z', repository: { nameWithOwner: 'o/r' } }] } } };
const act = (t, a) => { const r = JSON.parse(t.b.spec('act', a) || '{}'); t.b.tick(4); return r; };
async function open(t, params = {}) {
  t.web.serve(GH, { total_count: 0, items: [] });
  t.web.serve(GQL, answer);
  await t.mount('spec', { screen: 'github', source: 'github', user: 'octo', ...params });
  const n = t.web.asked.length;
  act(t, { do: 'github.connect', token: 'github_pat_test0000abcd' }); t.wait(2000);
  t.web.asked.splice(0, n), t.web.bodies.splice(0, n), t.web.auth.splice(0, n);  // only the reads with the token count
  return t;
}
const posts = (t) => t.web.bodies.filter(Boolean);

export default {
  id: 'github_graphql', family: 'device', about: 'With a token the GitHub feed reads everything in one GraphQL request.',
  tests: [
    { name: 'one GraphQL request, no REST reads; the lists and counts from its answer', async run(t) {
      await open(t);
      const n = t.web.asked.length;
      t.eq(t.web.asked.filter((u) => u !== GQL).length, 0, 'no REST read');
      t.ok(posts(t).length >= 1 && n === posts(t).length, `one POST a round (${n} reads)`);
      t.ok(t.texts().includes('Review me please'), 'a review request shows');
      t.ok(t.texts().includes('9') || t.texts().includes('8'), 'counts from issueCount');
      t.ok(t.texts().some((s) => s.includes('9 need you') || s === '9'), `needs = 8 reviews + 1 assigned (${t.texts().slice(0, 10).join(' / ')})`);
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'review requests: only you by name by default, you and your teams when set', async run(t) {
      await open(t);
      t.ok(posts(t).some((b) => b.includes('user-review-requested:octo')), 'default: user-review-requested');
      act(t, { do: 'github.connect', token: '' });
      await open(t, { reviews: 'teams' });
      t.ok(posts(t).some((b) => /[^-]review-requested:octo/.test(b) && !b.includes('user-review-requested')), 'teams: review-requested');
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'tap a row: its details (concept A: meta, title, by line, status chips, QR, checks as badges); Back: the list', async run(t) {
      await open(t);
      t.tap('PR 3'); t.wait(1500);
      const x = t.objs().map((o) => o.text).filter(Boolean);  // all of the view, also below the fold
      const has = (re) => x.some((s) => re.test(s));
      t.ok(has(/^R · #3$/i) && has(/^FEATURE-3 → MAIN$/i) && x.includes('PR 3'), `repo and number, the branch line, the title (${x.slice(0, 14).join(' / ')})`);
      t.ok(has(/^ada · \d+[hd] · 4 files · \+12 −3$/), 'who, when, how big');
      t.ok(has(/^assigned$/i) && has(/^ci fail$/i), 'the status chips: why it needs you, CI');
      t.ok(has(/scan to open/i), 'the QR to open it');
      t.ok(has(/checks · 1 · 1 failing/i) && has(/^test$/i), 'the checks line and the failing check as a badge');
      t.ok(!x.includes('Review me please'), 'the lists are hidden');
      t.tap({ clk: 0 }); t.wait(500);  // the header's Back
      t.ok(t.texts().includes('Review me please'), 'Back: the list again');
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'Mine: up to 10, drafts and ready together, the last updated first (as GitHub gives them)', async run(t) {
      const au = { issueCount: 3, nodes: [pr(7, { title: 'Newest draft', draft: true }), pr(8, { title: 'Approved older', review: 'APPROVED' }), pr(9, { title: 'Oldest draft', draft: true })] };
      t.web.serve(GQL, { data: { ...answer.data, au } });
      await t.mount('spec', { screen: 'github', source: 'github', user: 'octo', view: 'mine' });
      act(t, { do: 'github.connect', token: 'github_pat_test0000abcd' }); t.wait(2000);
      const x = t.objs().map((o) => o.text).filter(Boolean), at = (s) => x.indexOf(s);
      t.ok(at('Newest draft') >= 0 && at('Newest draft') < at('Approved older') && at('Approved older') < at('Oldest draft'), `GitHub's order kept (${x.filter((s) => /draft|older/i.test(s)).join(' / ')})`);
      t.ok(posts(t).some((b) => b.includes('first:10')), 'asks for 10 of your own');
      t.eq(posts(t).length, 1, 'one request a round, not two');
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'a row whose checks change is drawn again (the grid rebuilds a cell with no update path)', async run(t) {
      const au = (ck) => ({ issueCount: 1, nodes: [pr(7, { title: 'Moving checks', checks: ck })] });
      t.web.serve(GQL, { data: { ...answer.data, au: au([{ name: 'build', status: 'IN_PROGRESS', conclusion: null }]) } });
      await t.mount('spec', { screen: 'github', source: 'github', user: 'octo', view: 'mine' });
      act(t, { do: 'github.connect', token: 'github_pat_test0000abcd' }); t.wait(2000);
      t.ok(t.texts().includes('0 of 1 checks'), 'running: 0 of 1');
      t.web.serve(GQL, { data: { ...answer.data, au: au([{ name: 'build', status: 'COMPLETED', conclusion: 'SUCCESS' }]) } });
      act(t, { do: 'github.connect', token: 'github_pat_test0000abce' }); t.wait(2000);  // a new token: a round now
      t.ok(t.texts().includes('1 of 1 checks') && !t.texts().includes('0 of 1 checks'), `done: 1 of 1, the old row gone (${t.texts().filter((x) => /checks/.test(x)).join(' / ')})`);
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'with a token: a round every minute on the lists, every 15 s while a pull request\'s details show', async run(t) {
      await open(t);
      let n = posts(t).length;
      t.wait(66000);
      const list = posts(t).length - n;
      t.ok(list >= 1 && list <= 2, `lists: about one a minute (${list} in 66 s)`);
      t.tap('PR 3'); t.wait(500);
      n = posts(t).length;
      t.wait(46000);
      const det = posts(t).length - n;
      t.ok(det >= 3 && det <= 4, `details: about every 15 s (${det} in 46 s)`);
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'without a token: the REST reads, user-review-requested by default', async run(t) {
      t.web.serve(GH, { total_count: 0, items: [] });
      await t.mount('spec', { screen: 'github', source: 'github', user: 'octo' }); t.wait(2000);
      t.eq(posts(t).length, 0, 'no POST');
      t.ok(t.web.asked.some((u) => u.includes('user-review-requested:octo')), 'REST search for review requests by name');
    } },
  ],
};
