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

export default async () => {
  const url = process.env.SUPABASE_URL?.replace(/\/+$/, "");
  const key = publicKey(process.env);
  if (!url || !key) return json({ error: "Faltan SUPABASE_URL y SUPABASE_PUBLISHABLE_KEY (nunca la secret)" }, 500);

  const query =
    "select=id,type,name,author,description,github_repo,cia_url,dsx_url,version,official" +
    "&status=eq.approved&order=name.asc&limit=1000";
  const response = await fetch(`${url}/rest/v1/items?${query}`, { headers: { apikey: key } });
  if (!response.ok) return json({ error: `Supabase ${response.status}` }, 503);

  const items = await buildCatalog(await response.json(), {
    fetch,
    token: process.env.GITHUB_TOKEN,
  });
  return json({ items }, 200, {
    "Cache-Control": "public, max-age=0, must-revalidate",
    "Netlify-CDN-Cache-Control": "public, max-age=300, stale-while-revalidate=600, durable",
  });
};

export const config = { path: "/api/catalog.json" };
