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
    { name: 'tap a row: its details (branch, size, author, every check); Back: the list again', async run(t) {
      await open(t);
      t.tap('PR 3'); t.wait(1500);
      const x = t.objs().map((o) => o.text).filter(Boolean);  // all of the view, also below the fold
      t.ok(x.includes('PR 3') && x.includes('feature-3 \u2192 main'), `the details: title and branch (${x.slice(0, 16).join(' / ')})`);
      t.ok(x.some((s) => s.includes('4 files')) && x.some((s) => s.includes('ada')), 'size with files, the author');
      t.ok(x.includes('test') && x.includes('Failed'), 'the failing check');
      const ci = x.indexOf('CI');
      t.ok(ci > 0 && x[ci + 1] === 'Failing \u00b7 1 of 1' && x.indexOf('Status') < ci && ci < x.indexOf('Review'), `CI second: ${x.slice(x.indexOf('Status'), x.indexOf('Status') + 6).join(' / ')}`);
      t.ok(!x.includes('Review me please'), 'the lists are hidden');
      t.tap({ clk: 0 }); t.wait(500);  // the header's Back
      t.ok(t.texts().includes('Review me please'), 'Back: the list again');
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
