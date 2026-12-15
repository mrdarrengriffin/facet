import type { APIRoute } from 'astro';

export const prerender = false;

/** The public APIs a feed's direct source may read (core/net.h): GET only, these hosts and paths only. */
const READS = [
  /^https:\/\/api\.adsb\.lol\/v2\/point\/-?\d{1,2}(\.\d+)?\/-?\d{1,3}(\.\d+)?\/\d{1,3}$/,  // the flights feed (core/flights_source.cpp)
  /^https:\/\/api\.open-meteo\.com\/v1\/forecast\?latitude=-?\d{1,2}\.\d{2}&longitude=-?\d{1,3}\.\d{2}&[a-z0-9_=,&]+$/,  // the weather feed (core/weather_source.cpp)
  /^https:\/\/api\.github\.com\/search\/issues\?per_page=\d{1,2}&sort=updated&q=[A-Za-z0-9:+_.-]+$/,  // the GitHub feed's searches (core/github_source.cpp)
  /^https:\/\/api\.github\.com\/repos\/[\w.-]+\/[\w.-]+\/pulls\/\d+(\/reviews\?per_page=50)?$/,  // a pull request, its reviews
  /^https:\/\/api\.github\.com\/repos\/[\w.-]+\/[\w.-]+\/commits\/[0-9a-f]{40}\/check-runs\?per_page=20$/,  // its checks
];

/**
 * GET /api/wasm/web?url=<url>: one web read for the WASM module's feeds (core/net.h, core/main.cpp fw_net_gets), made
 * here because those APIs send no CORS headers. Streams the body back as the API sent it (the module caps it). The
 * site's status (x-facet-status; a failure is a 502 with "the site answered N") and its rate-limit headers go back with
 * it, so the module paces itself and tells a 429 from a network failure as on a panel (core/net.h head()).
 * x-facet-auth: the read's Authorization (core/net.h auth: the GitHub feed's optional token), sent on to GitHub only.
 */
const PASS = ['x-ratelimit-limit', 'x-ratelimit-remaining', 'x-ratelimit-reset', 'retry-after'];
/** the POSTs a feed may make: GitHub's GraphQL (the GitHub feed with a token: one query for everything), JSON, 8 KB at most */
const POSTS = [/^https:\/\/api\.github\.com\/graphql$/];
async function read(u: URL, request: Request, post: boolean): Promise<Response> {
  const url = u.searchParams.get('url') ?? '';
  if (!(post ? POSTS : READS).some((r) => r.test(url))) return new Response('not a read a feed may make', { status: 403 });
  try {
    const headers: Record<string, string> = { Accept: 'application/json', 'User-Agent': 'Facet workbench' };
    const auth = request.headers.get('x-facet-auth');
    if (auth && /^Bearer [\w.-]{1,255}$/.test(auth) && url.startsWith('https://api.github.com/')) headers.Authorization = auth;
    let body: string | undefined;
    if (post) {
      body = await request.text();
      if (body.length > 8192) return new Response('too big a query', { status: 413 });
      headers['Content-Type'] = 'application/json';
    }
    const r = await fetch(url, { method: post ? 'POST' : 'GET', headers, body, signal: AbortSignal.timeout(15000) });
    const head: Record<string, string> = { 'Cache-Control': 'no-store', 'x-facet-status': String(r.status) };
    for (const k of PASS) { const v = r.headers.get(k); if (v) head[k] = v; }
    if (!r.ok) return new Response(`the site answered ${r.status}`, { status: 502, headers: head });
    return new Response(r.body, { headers: { ...head, 'Content-Type': 'application/json' } });
  } catch (e: any) { return new Response(String(e?.message || e), { status: 502 }); }
}
export const GET: APIRoute = ({ url, request }) => read(url, request, false);
/** POST /api/wasm/web?url=<url> with the JSON body: one of POSTS (core/net.h post) */
export const POST: APIRoute = ({ url, request }) => read(url, request, true);
