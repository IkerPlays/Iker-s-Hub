// Runs when a proposal issue gets the label "aceptado" or "rechazado".
import { github } from "../../netlify/lib/github.mjs";
import { supabaseUrl } from "../../netlify/lib/http.mjs";
import { keyHeaders, secretKey } from "../../netlify/lib/keys.mjs";
import { issueRevision } from "../../netlify/lib/submissions.mjs";

const env = process.env;
const url = supabaseUrl(env);
const key = secretKey(env);
const number = Number(env.ISSUE_NUMBER);
const accept = env.LABEL === "aceptado";
if (!url || !key) throw new Error("Add the SUPABASE_URL and SUPABASE_SECRET_KEY repository secrets");

const headers = { ...keyHeaders(key), "Content-Type": "application/json" };
// the proposal is found by the number the server saved, never by the issue text
const found = await fetch(`${url}/rest/v1/submissions?issue_number=eq.${number}&status=eq.pending&select=id`, {
  headers,
});
if (!found.ok) throw new Error(`Supabase ${found.status}`);
const [submission] = await found.json();
if (!submission) {
  console.log(`Issue #${number} has no pending proposal; nothing to do.`);
} else {
  const issues = github(env.GITHUB_TOKEN, env.GITHUB_REPOSITORY);
  // to say why it is rejected, comment on the issue before adding the label
  const reason = accept ? "" : await issues.lastComment(number).catch(() => "");
  // what the issue showed when the label was added
  const seen = issueRevision(env.ISSUE_BODY);
  const done = await fetch(`${url}/rest/v1/rpc/review_submission`, {
    method: "POST",
    headers,
    body: JSON.stringify({ p_id: submission.id, p_accept: accept, ...(reason && { p_reason: reason }),
      ...(seen && { p_seen: seen }) }),
  });
  if (!done.ok) {
    const problem = await done.text();
    await issues.comment(number, "No se ha podido revisar. Quita la etiqueta, mira la propuesta y vuelve a ponerla, " +
      "o revísala desde la web.").catch(() => {});
    throw new Error(`Supabase ${done.status}: ${problem}`);
  }
  await issues.closeIssue(number, accept, reason);
}
