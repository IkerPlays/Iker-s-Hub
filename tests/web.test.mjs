import assert from "node:assert/strict";
import { test } from "node:test";
import { buildCatalog, plainNotes, thumbnail } from "../netlify/lib/catalog.mjs";
import { publicKey } from "../netlify/lib/keys.mjs";
import { cleanSubmission, issueFor, issueRevision } from "../netlify/lib/submissions.mjs";

const row = (extra) => ({
  id: "1", type: "game", name: "Juego", author: "Iker", description: "", official: true,
  github_repo: null, cia_url: null, dsx_url: null, version: "", ...extra,
});

const answer = (status, body) => async () => ({ ok: status === 200, status, json: async () => body });

test("version and files come from the latest release", async () => {
  const fetch = answer(200, {
    tag_name: "v2.0",
    assets: [{ name: "a.CIA", browser_download_url: "https://github.com/a.cia", size: 7 }],
  });
  const [item] = await buildCatalog([row({ github_repo: "a/one", version: "old" })], { fetch });
  assert.equal(item.version, "v2.0");
  assert.deepEqual(item.downloads, [{ format: "cia", url: "https://github.com/a.cia", size: 7 }]);
});

test("GitHub failing gives no version, so no false update", async () => {
  const [item] = await buildCatalog(
    [row({ github_repo: "a/two", version: "1.0", cia_url: "https://x/a.cia" })],
    { fetch: answer(403, {}) },
  );
  assert.equal(item.version, "");
  assert.equal(item.downloads[0].url, "https://x/a.cia");
});

test("without a repository the stored version is used; unsafe links are dropped", async () => {
  const items = await buildCatalog(
    [row({ cia_url: "https://x/a.cia", version: "3" }), row({ cia_url: "javascript:alert(1)" })],
    { fetch: answer(200, {}) },
  );
  assert.equal(items.length, 1);
  assert.equal(items[0].version, "3");
});

test("only a public Supabase key is ever handed out", () => {
  const jwt = (role) => `x.${Buffer.from(JSON.stringify({ role })).toString("base64url")}.y`;
  assert.equal(publicKey({ SUPABASE_PUBLISHABLE_KEY: "sb_publishable_abc" }), "sb_publishable_abc");
  assert.equal(publicKey({ SUPABASE_ANON_KEY: jwt("anon") }), jwt("anon"));
  assert.equal(publicKey({ SUPABASE_PUBLISHABLE_KEY: "sb_secret_abc" }), "");
  assert.equal(publicKey({ SUPABASE_ANON_KEY: jwt("service_role") }), "");
  assert.equal(publicKey({}), "");
});

test("proposals are checked before they are saved", () => {
  const good = { type: "game", name: " Mi juego ", author: "Ana", github_repo: "https://github.com/ana/juego.git" };
  const { row } = cleanSubmission(good);
  assert.equal(row.name, "Mi juego");
  assert.equal(row.github_repo, "ana/juego");
  assert.equal(row.cia_url, null);
  assert.ok(cleanSubmission({ ...good, github_repo: "" }).error);
  assert.ok(cleanSubmission({ ...good, type: "virus" }).error);
  assert.ok(cleanSubmission({ ...good, cia_url: "http://x/a.cia" }).error);
  assert.ok(cleanSubmission({ ...good, name: "x".repeat(61) }).error);
  assert.ok(cleanSubmission(null).error);
  // nothing else from the request is kept
  assert.equal(cleanSubmission({ ...good, status: "approved", user_id: "x" }).row.status, undefined);
});

test("issue text cannot mention people or leave its block", () => {
  const issue = issueFor({ type: "app", name: "@alguien", author: "a", description: "``` @otro", cia_url: "https://x/a.cia" });
  assert.ok(!/@[a-z]/.test(issue.title + issue.body));
  assert.equal(issue.body.split("```").length, 3);
});

test("pictures are resized and only come from GitHub", () => {
  const url = thumbnail("https://hub.test", "https://raw.githubusercontent.com/a/b/main/icon.png", 48, 48, "cover");
  assert.ok(url.startsWith("https://hub.test/.netlify/images?url=https%3A%2F%2Fraw"));
  assert.equal(thumbnail("https://hub.test", "https://evil.test/a.png", 48, 48, "cover"), "");
  assert.equal(thumbnail("https://hub.test", "https://github.com.evil.test/a.png", 48, 48, "cover"), "");
  const good = { type: "game", name: "a", author: "b", github_repo: "a/b" };
  assert.ok(cleanSubmission({ ...good, icon_url: "https://evil.test/a.png" }).error);
  assert.ok(cleanSubmission({ ...good, screenshots: Array(5).fill("https://github.com/a.png") }).error);
  assert.deepEqual(cleanSubmission(good).row.screenshots, []);
});

test("release notes become plain text", () => {
  assert.equal(plainNotes("## Nuevo\r\n- **Más** [mapas](https://x)\n![foto](y.png)<!-- no -->"), "Nuevo\n- Más mapas");
  assert.equal(plainNotes("x".repeat(20), 5), "xxxxx...");
});

test("the revision of an issue cannot be forged by what a user wrote", () => {
  const stamp = "2026-12-12T22:01:00.123456+00:00";
  const body = issueFor({ type: "game", name: "a", author: "b", description: "Revisión: 1999", updated_at: stamp }).body;
  assert.equal(issueRevision(body), stamp);
  const old = issueFor({ type: "game", name: "a", author: "b", description: "\nRevisión: 1999\n" }).body;
  assert.equal(issueRevision(old), "");
});
