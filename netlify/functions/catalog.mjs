import { createHash } from "node:crypto";
import { buildCatalog } from "../lib/catalog.mjs";
import { publicKey } from "../lib/keys.mjs";

const json = (body, status, headers = {}) =>
  new Response(JSON.stringify(body), {
    status,
    headers: {
      "Content-Type": "application/json; charset=utf-8",
      "Access-Control-Allow-Origin": "*",
      ...headers,
    },
  });

export default async (request) => {
  const url = process.env.SUPABASE_URL?.replace(/\/+$/, "");
  const key = publicKey(process.env);
  if (!url || !key) return json({ error: "Faltan SUPABASE_URL y SUPABASE_PUBLISHABLE_KEY (nunca la secret)" }, 500);

  // every column: it keeps working while schema.sql has not been run again, and
  // only the fields picked in toItem are sent out
  const query = "select=*&status=eq.approved&order=name.asc&limit=1000";
  const response = await fetch(`${url}/rest/v1/items?${query}`, { headers: { apikey: key } });
  if (!response.ok) return json({ error: `Supabase ${response.status}` }, 503);

  const items = await buildCatalog(await response.json(), {
    fetch,
    token: process.env.GITHUB_TOKEN,
    origin: new URL(request.url).origin,
  });
  // the consoles ask every few seconds: the CDN answers most of those, and the
  // tag saves sending a list they already have
  const body = { items };
  const tag = `"${createHash("sha1").update(JSON.stringify(body)).digest("base64url")}"`;
  return json(body, 200, {
    ETag: tag,
    "Cache-Control": "public, max-age=0, must-revalidate",
    // no stale-while-revalidate: with it every check ran the function
    "Netlify-CDN-Cache-Control": "public, max-age=10, durable",
  });
};

export const config = { path: "/api/catalog.json" };
