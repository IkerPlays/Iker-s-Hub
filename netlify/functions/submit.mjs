// A signed in user proposes a game or app, or corrects a proposal: it is saved
// as pending with its issue. Nothing is published until an admin accepts it.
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

  const input = await request.json().catch(() => null);
  const { row, error } = cleanSubmission(input);
  if (error) return json({ error }, 400);

  const headers = { ...keyHeaders(secret), "Content-Type": "application/json", Prefer: "return=representation" };
  const rest = async (path, options = {}) => {
    const response = await fetch(`${url}/rest/v1/${path}`, { headers, ...options });
    const body = await response.json().catch(() => null);
    return { ok: response.ok, status: response.status, body };
  };
  const failed = (answer) => {
    const message = answer.body?.message || `Supabase ${answer.status}`;
    // the old rule only knew GitHub and names itself in the error
    const old = /github_repo_check/.test(message);
    return json({ error: old ? "La base de datos está sin actualizar: vuelve a ejecutar supabase/schema.sql." : message }, 400);
  };

  // with an id, an existing proposal is being corrected instead of a new one sent
  let existing = null;
  if (input?.id !== undefined && input.id !== "") {
    if (!Number.isInteger(input.id)) return json({ error: "Propuesta no válida." }, 400);
    const found = await rest(`submissions?id=eq.${input.id}&select=*`);
    if (!found.ok) return failed(found);
    existing = found.body?.[0];
    const own = existing?.user_id === user.id;
    const admin = existing && !own &&
      (await rest(`admins?user_id=eq.${encodeURIComponent(user.id)}&select=user_id`)).body?.length > 0;
    if (!own && !admin) return json({ error: "Esa propuesta no es tuya." }, 403);
    if (existing.status === "approved") return json({ error: "Ya está publicada: propón un cambio." }, 409);
    // only its author can send a rejected one back
    if (existing.status === "rejected" && !own) return json({ error: "Esa propuesta ya se rechazó." }, 409);
    row.target_item = existing.target_item || null;
  }

  // empty new columns are left out, so this keeps working before schema.sql is
  // run again; an edit has to send them to be able to empty them
  const has = (column) => existing && column in existing;
  if (!row.icon_url && !has("icon_url")) delete row.icon_url;
  if (!row.screenshots.length && !has("screenshots")) delete row.screenshots;
  if (!row.target_item && !has("target_item")) delete row.target_item;
  if (!row.category && !has("category")) delete row.category;

  if (row.target_item && !existing) {
    const owned = await rest(`items?id=eq.${row.target_item}&owner=eq.${encodeURIComponent(user.id)}&select=id`);
    if (!owned.ok || !owned.body.length) return json({ error: "Esa publicación no es tuya." }, 403);
  }

  const reopen = existing?.status === "rejected";
  let submission;
  if (existing) {
    if (reopen) {
      // the database only limits new rows, so sending one back is checked here
      const waiting = await rest(`submissions?user_id=eq.${encodeURIComponent(user.id)}&status=eq.pending&select=id`);
      if (!waiting.ok) return failed(waiting);
      if (waiting.body.length >= 5) return json({ error: "Tienes demasiadas propuestas pendientes." }, 429);
    }
    const changes = { ...row, status: "pending", reviewed_at: null, ...(has("reject_reason") && { reject_reason: null }) };
    // the status in the filter: it may have been reviewed while it was being edited
    const saved = await rest(`submissions?id=eq.${existing.id}&status=eq.${existing.status}`, {
      method: "PATCH",
      body: JSON.stringify(changes),
    });
    if (!saved.ok) return failed(saved);
    [submission] = saved.body;
    if (!submission) return json({ error: "La acaban de revisar. Recarga la página." }, 409);
  } else {
    const saved = await rest("submissions", { method: "POST", body: JSON.stringify({ ...row, user_id: user.id }) });
    if (!saved.ok) return failed(saved);
    [submission] = saved.body;
  }

  // without the issue the proposal is still there for the admin on the web
  try {
    if (!env.GITHUB_TOKEN) throw new Error("GITHUB_TOKEN is not set");
    const issues = github(env.GITHUB_TOKEN, repository(env));
    if (submission.issue_number) {
      await issues.updateIssue(submission.issue_number, issueFor(submission), { reopen });
      return json({ ok: true, issue: submission.issue_number });
    }
    const number = await issues.openIssue(issueFor(submission));
    const linked = await rest(`submissions?id=eq.${submission.id}`, {
      method: "PATCH",
      body: JSON.stringify({ issue_number: number }),
    });
    if (!linked.ok) throw new Error(`Supabase ${linked.status}`);
    return json({ ok: true, issue: number });
  } catch (problem) {
    console.error("could not open or update the issue:", problem.message);
    return json({ ok: true, issue: null });
  }
};

export const config = { path: "/api/submit" };
