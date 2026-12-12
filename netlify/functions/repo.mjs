// What a GitLab, Codeberg or Gitea project says about itself, for the form.
// Asked from the server because those sites may not answer a browser directly.
import { cleanRepo, lookupRepo, parseRepo } from "../../web/forges.js";

const json = (body, status = 200, headers = {}) =>
  new Response(JSON.stringify(body), {
    status,
    headers: { "Content-Type": "application/json; charset=utf-8", ...headers },
  });

export default async (request) => {
  // only the hosts forges.js knows ever get asked
  const repo = cleanRepo(new URL(request.url).searchParams.get("repo"));
  if (!repo || parseRepo(repo).kind === "github") return json({ error: "Repositorio no válido." }, 400);
  try {
    const info = await lookupRepo(repo, fetch, {
      headers: { "User-Agent": "IkersHub" },
      signal: AbortSignal.timeout(5000),
    });
    if (!info) return json({ error: "No se encuentra el repositorio." }, 404);
    return json(info, 200, { "Netlify-CDN-Cache-Control": "public, max-age=60" , "Netlify-Vary": "query=repo" });
  } catch {
    return json({ error: "El servidor del repositorio no responde." }, 502);
  }
};

export const config = { path: "/api/repo" };
