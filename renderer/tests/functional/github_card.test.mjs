// The GitHub screen's Home card and its small tiles (specs/github.json card; core/github_source.cpp card_value /
// card_sub / card_badge; the Entity tile's badge for 1x1 and half, screens/home.cpp): your open pull requests big ("10",
// "open") and a Count badge after the name with how many need you, none at zero. The fake web: never the real GitHub.
const GH = /^https:\/\/api\.github\.com\//, GQL = 'https://api.github.com/graphql';
const pr = (n) => ({ number: n, title: `PR ${n}`, isDraft: false, createdAt: '2026-12-10T00:00:00Z', updatedAt: '2026-12-14T00:00:00Z', additions: 1, deletions: 1,
  changedFiles: 1, headRefName: 'x', baseRefName: 'main', author: { login: 'me' }, reviewDecision: null, repository: { nameWithOwner: 'o/r' }, commits: { nodes: [] } });
const data = (needs) => ({ data: { rq: { issueCount: needs, nodes: Array.from({ length: needs }, (_, i) => pr(i + 1)) }, as: { issueCount: 0, nodes: [] },
  au: { issueCount: 10, nodes: [pr(40)] }, mg: { nodes: [] } } });
const act = (t, a) => { const r = JSON.parse(t.b.spec('act', a) || '{}'); t.b.tick(4); return r; };
async function home(t, needs) {
  t.web.serve(GH, { total_count: 0, items: [] }); t.web.serve(GQL, data(needs));
  const gh = (id) => ({ id, kind: 'github', params: { source: 'github', user: 'octo' } });
  await t.device({ v: 2, rev: 9, start: 'h', pages: [
    { id: 'h', kind: 'home', name: 'Test', cards: [{ t: 'page', page: 'g1', size: '2x1' }, { t: 'page', page: 'g2', size: '1x1' }, { t: 'page', page: 'g3', size: 'half' }] },
    gh('g1'), gh('g2'), gh('g3')] });
  act(t, { do: 'github.connect', token: 'github_pat_test0000abcd' });
  t.wait(3000); t.b.settle(800);
  return t;
}

export default {
  id: 'github_card', family: 'screens', about: 'The GitHub Home card and tiles: your open ones big, a badge with how many need you.',
  tests: [
    { name: 'something needs you: a badge "3" on the card, the 1x1 and the half; "10" open big', async run(t) {
      await home(t, 3);
      const x = t.texts();
      t.eq(x.filter((s) => s === '3').length, 3, 'a badge "3" on each size');
      t.eq(x.filter((s) => s === '10').length, 3, 'your 10 open on each');
      t.has(x, /^open$/, 'the card\'s "open" line');
      act(t, { do: 'github.connect', token: '' });
    } },
    { name: 'nothing needs you: no badge anywhere', async run(t) {
      await home(t, 0);
      t.eq(t.texts().filter((s) => s === '0').length, 0, 'no badge (and no "0" pill)');
      t.eq(t.texts().filter((s) => s === '10').length, 3, 'your 10 open on each');
      act(t, { do: 'github.connect', token: '' });
    } },
  ],
};
