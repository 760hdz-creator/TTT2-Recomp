// The site's /api/* is the game server's public API (server/PROTOCOL.md "Public API"), fetched here and kept at the
// edge for the time the server says: visitors never reach the server itself, and the page needs no second origin.
// ORIGIN (a Pages variable) is the API's address, e.g. http://ttt2.8gramlabs.com:28280
export async function onRequestGet({ request, env, params, waitUntil }) {
  const path = "/" + [].concat(params.path || []).join("/");
  if (!/^\/v1\/[a-z/]{1,40}$/.test(path)) return json({ error: "no such address" }, 404);
  const url = new URL(request.url);
  if (url.search.length > 200) return json({ error: "bad request" }, 400);
  const origin = (env.ORIGIN || "").replace(/\/+$/, "");
  if (!origin) return json({ error: "the site has no server address" }, 503);
  const key = new Request(url.origin + "/api" + path + url.search);
  const cache = caches.default;
  const hit = await cache.match(key);
  if (hit) return hit;
  let answer;
  try {
    answer = await fetch(origin + path + url.search, { headers: { accept: "application/json" }, signal: AbortSignal.timeout(8000) });
  } catch {
    return json({ error: "the game server does not answer" }, 502);
  }
  // an answer that is not the server's own (the address does not resolve, a proxy's error page)
  if (!(answer.headers.get("content-type") || "").includes("application/json")) return json({ error: "the game server does not answer" }, 502);
  const body = await answer.text();
  const kept = answer.ok ? answer.headers.get("cache-control") || "public, max-age=10" : "public, max-age=5";
  const out = new Response(body, { status: answer.status, headers: { "content-type": "application/json; charset=utf-8",
    "cache-control": kept, "x-content-type-options": "nosniff" } });
  if (answer.status < 500) waitUntil(cache.put(key, out.clone()));
  return out;
}

function json(value, status) {
  return new Response(JSON.stringify(value), { status, headers: { "content-type": "application/json; charset=utf-8", "cache-control": "no-store" } });
}
