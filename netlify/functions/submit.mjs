// A signed in user proposes a game or app: it is saved as pending and an issue
// is opened. Nothing is published until an admin accepts it.
import { github } from "../lib/github.mjs";
import { json, repository, supabaseUrl } from "../lib/http.mjs";
import { keyHeaders, publicKey, secretKey } from "../lib/keys.mjs";
import { cleanSubmission, issueFor } from "../lib/submissions.mjs";

export default async (request) => {
  if (request.method !== "POST") return json({ error: "Método no permitido." }, 405);
  const env = process.env;
  const url = supabaseUrl(env);
  const secret = secretKey(env);
  if (!url || !publicKey(env) || !secret) return json({ error: "Falta configurar Supabase en Netlify." }, 500);

  const authorization = request.headers.get("authorization") || "";
  const account = await fetch(`${url}/auth/v1/user`, {
    headers: { apikey: publicKey(env), Authorization: authorization },
  });
  if (!authorization || !account.ok) return json({ error: "Entra con tu cuenta." }, 401);
  const user = await account.json();

  const { row, error } = cleanSubmission(await request.json().catch(() => null));
  if (error) return json({ error }, 400);

  const headers = { ...keyHeaders(secret), "Content-Type": "application/json", Prefer: "return=representation" };
  const saved = await fetch(`${url}/rest/v1/submissions`, {
    method: "POST",
    headers,
    body: JSON.stringify({ ...row, user_id: user.id }),
  });
  if (!saved.ok) {
    const problem = await saved.json().catch(() => ({}));
    return json({ error: problem.message || `Supabase ${saved.status}` }, 400);
  }
  const [submission] = await saved.json();

  // without the issue the proposal is still there for the admin on the web
  try {
    if (!env.GITHUB_TOKEN) throw new Error("GITHUB_TOKEN is not set");
    const number = await github(env.GITHUB_TOKEN, repository(env)).openIssue(issueFor(submission));
    const linked = await fetch(`${url}/rest/v1/submissions?id=eq.${submission.id}`, {
      method: "PATCH",
      headers,
      body: JSON.stringify({ issue_number: number }),
    });
    if (!linked.ok) throw new Error(`Supabase ${linked.status}`);
    return json({ ok: true, issue: number });
  } catch (problem) {
    console.error("could not open the issue:", problem.message);
    return json({ ok: true, issue: null });
  }
};

export const config = { path: "/api/submit" };
