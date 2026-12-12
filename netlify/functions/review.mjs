// An admin accepts or rejects a proposal from the web. The database checks that
// the caller really is an admin; then the issue is closed.
import { github } from "../lib/github.mjs";
import { json, repository, supabaseUrl } from "../lib/http.mjs";
import { publicKey } from "../lib/keys.mjs";

export default async (request) => {
  if (request.method !== "POST") return json({ error: "Método no permitido." }, 405);
  const env = process.env;
  const url = supabaseUrl(env);
  if (!url || !publicKey(env)) return json({ error: "Falta configurar Supabase en Netlify." }, 500);
  const authorization = request.headers.get("authorization") || "";
  const input = await request.json().catch(() => null);
  if (!authorization || !Number.isInteger(input?.id) || typeof input.accept !== "boolean")
    return json({ error: "Petición no válida." }, 400);

  const response = await fetch(`${url}/rest/v1/rpc/review_submission`, {
    method: "POST",
    headers: { apikey: publicKey(env), Authorization: authorization, "Content-Type": "application/json" },
    body: JSON.stringify({ p_id: input.id, p_accept: input.accept,
      ...(String(input.reason || "").trim() && { p_reason: String(input.reason).trim() }),
      ...(typeof input.seen === "string" && input.seen && { p_seen: input.seen }) }),
  });
  const submission = await response.json().catch(() => ({}));
  if (!response.ok) return json({ error: submission.message || `Supabase ${response.status}` }, 403);

  let issueClosed = true;
  if (submission.issue_number && env.GITHUB_TOKEN) {
    try {
      await github(env.GITHUB_TOKEN, repository(env)).closeIssue(submission.issue_number, input.accept, submission.reject_reason || "");
    } catch (problem) {
      console.error("could not close the issue:", problem.message);
      issueClosed = false;
    }
  }
  return json({ ok: true, issueClosed });
};

export const config = { path: "/api/review" };
