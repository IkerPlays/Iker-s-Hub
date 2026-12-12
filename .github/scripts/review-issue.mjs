// Runs when a proposal issue gets the label "aceptado" or "rechazado".
import { github } from "../../netlify/lib/github.mjs";
import { supabaseUrl } from "../../netlify/lib/http.mjs";
import { keyHeaders, secretKey } from "../../netlify/lib/keys.mjs";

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
  const done = await fetch(`${url}/rest/v1/rpc/review_submission`, {
    method: "POST",
    headers,
    body: JSON.stringify({ p_id: submission.id, p_accept: accept }),
  });
  if (!done.ok) throw new Error(`Supabase ${done.status}: ${await done.text()}`);
  await github(env.GITHUB_TOKEN, env.GITHUB_REPOSITORY).closeIssue(number, accept);
}
