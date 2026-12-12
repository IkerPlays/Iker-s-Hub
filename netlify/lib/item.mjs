// The repository of a published entry, for the functions that are asked by id.
// Only entries of the catalog can be asked about, so they cannot be used to
// read anything else.
import { json, supabaseUrl } from "./http.mjs";
import { publicKey } from "./keys.mjs";

export async function itemRepo(request, env = process.env) {
  const url = supabaseUrl(env);
  const key = publicKey(env);
  const id = new URL(request.url).searchParams.get("id") || "";
  if (!url || !key) return { error: json({ error: "Falta configurar Supabase en Netlify." }, 500) };
  if (!/^[0-9a-f-]{36}$/i.test(id)) return { error: json({ error: "Petición no válida." }, 400) };
  const found = await fetch(`${url}/rest/v1/items?select=github_repo&status=eq.approved&id=eq.${id}`, {
    headers: { apikey: key },
  });
  if (!found.ok) return { error: json({ error: `Supabase ${found.status}` }, 503) };
  const [item] = await found.json();
  if (!item?.github_repo) return { error: json({ error: "No tiene repositorio." }, 404) };
  return { repo: item.github_repo };
}

export function cached(body, seconds) {
  const response = json(body);
  response.headers.set("Cache-Control", "public, max-age=0, must-revalidate");
  response.headers.set("Netlify-CDN-Cache-Control", `public, max-age=${seconds}, durable`);
  response.headers.set("Netlify-Vary", "query=id");
  return response;
}
