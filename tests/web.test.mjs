import assert from "node:assert/strict";
import { test } from "node:test";
import { buildCatalog } from "../netlify/lib/catalog.mjs";
import { publicKey } from "../netlify/lib/keys.mjs";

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
