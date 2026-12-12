// The releases, README and repository data of one published entry. Only entries
// of the catalog can be asked about, so this cannot be used to read anything else.
import { json, supabaseUrl } from "../lib/http.mjs";
import { publicKey } from "../lib/keys.mjs";
import { projectDetails } from "../lib/project.mjs";

export default async (request) => {
  const url = supabaseUrl(process.env);
  const key = publicKey(process.env);
  const id = new URL(request.url).searchParams.get("id") || "";
  if (!url || !key) return json({ error: "Falta configurar Supabase en Netlify." }, 500);
  if (!/^[0-9a-f-]{36}$/i.test(id)) return json({ error: "Petición no válida." }, 400);

  const found = await fetch(`${url}/rest/v1/items?select=github_repo&status=eq.approved&id=eq.${id}`, {
    headers: { apikey: key },
  });
  if (!found.ok) return json({ error: `Supabase ${found.status}` }, 503);
  const [item] = await found.json();
  if (!item?.github_repo) return json({ error: "No tiene repositorio." }, 404);

  try {
    const details = await projectDetails(item.github_repo, { fetch, token: process.env.GITHUB_TOKEN });
    if (!details) return json({ error: "No se encuentra el repositorio." }, 404);
    const response = json(details);
    response.headers.set("Cache-Control", "public, max-age=0, must-revalidate");
    response.headers.set("Netlify-CDN-Cache-Control", "public, max-age=90, durable");
    response.headers.set("Netlify-Vary", "query=id");
    return response;
  } catch (problem) {
    console.error("project:", problem.message);
    return json({ error: "El repositorio no responde ahora mismo." }, 502);
  }
};

export const config = { path: "/api/project" };
