import assert from "node:assert/strict";
import { test } from "node:test";
import submit from "../netlify/functions/submit.mjs";

Object.assign(process.env, {
  SUPABASE_URL: "https://db.test", SUPABASE_PUBLISHABLE_KEY: "sb_publishable_x",
  SUPABASE_SECRET_KEY: "sb_secret_x", GITHUB_TOKEN: "t",
});

// send a correction as `user`, with `stored` in the database
async function edit(stored, { user = "u1", admin = false, waiting = 0, raced = false, extra = {} } = {}) {
  const calls = [];
  const reply = (status, body) => ({ ok: status < 300, status, json: async () => body });
  const real = globalThis.fetch;
  globalThis.fetch = async (url, options = {}) => {
    const method = options.method || "GET";
    calls.push({ url: String(url), method, body: options.body && JSON.parse(options.body) });
    if (url.includes("/auth/v1/user")) return reply(200, { id: user });
    if (url.includes("/admins?")) return reply(200, admin ? [{ user_id: user }] : []);
    if (url.includes("status=eq.pending&select=id")) return reply(200, Array(waiting).fill({ id: 1 }));
    if (url.includes("/submissions?id=eq.") && method === "GET") return reply(200, stored ? [stored] : []);
    if (method === "PATCH" && url.includes("/submissions?"))
      return reply(200, raced ? [] : [{ ...stored, ...JSON.parse(options.body) }]);
    return reply(201, { number: 1 });
  };
  try {
    const response = await submit(new Request("https://hub.test/api/submit", {
      method: "POST",
      headers: { authorization: "Bearer x" },
      body: JSON.stringify({ id: 7, type: "game", name: "Nuevo", author: "yo", github_repo: "a/b", ...extra }),
    }));
    return { status: response.status, calls };
  } finally {
    globalThis.fetch = real;
  }
}

const stored = (more) => ({
  id: 7, user_id: "u1", status: "pending", issue_number: 3, target_item: null,
  icon_url: "https://github.com/a.png", screenshots: [], reject_reason: null, ...more,
});
const patch = (calls) => calls.find((c) => c.method === "PATCH" && c.url.includes("/submissions?"));
const issue = (calls) => calls.find((c) => c.method === "PATCH" && c.url.includes("/issues/3"));

test("the author corrects a pending proposal and can empty a picture", async () => {
  const { status, calls } = await edit(stored());
  assert.equal(status, 200);
  assert.equal(patch(calls).body.name, "Nuevo");
  assert.equal(patch(calls).body.icon_url, null);
  assert.ok(patch(calls).url.includes("status=eq.pending"));
  assert.equal(issue(calls).body.state, undefined);
});

test("a rejected one goes back to pending and reopens its issue", async () => {
  const { status, calls } = await edit(stored({ status: "rejected", reject_reason: "no" }));
  assert.equal(status, 200);
  assert.equal(patch(calls).body.status, "pending");
  assert.equal(patch(calls).body.reject_reason, null);
  assert.equal(issue(calls).body.state, "open");
  assert.deepEqual(issue(calls).body.labels, ["propuesta"]);
});

test("who cannot edit", async () => {
  for (const [row, options, status] of [
    [stored(), { user: "u2" }, 403],
    [null, {}, 403],
    [stored({ status: "approved" }), {}, 409],
    [stored({ status: "rejected" }), { user: "u2", admin: true }, 409],
    [stored({ status: "rejected" }), { waiting: 5 }, 429],
    [stored(), { raced: true }, 409],
  ]) {
    const result = await edit(row, options);
    assert.equal(result.status, status);
    assert.equal(issue(result.calls), undefined);
  }
});

test("an admin may tidy up a pending one, keeping its author and target", async () => {
  const { status, calls } = await edit(stored({ target_item: "11111111-1111-1111-1111-111111111111" }), {
    user: "boss", admin: true, extra: { target_item: "22222222-2222-2222-2222-222222222222" },
  });
  assert.equal(status, 200);
  assert.equal(patch(calls).body.user_id, undefined);
  assert.equal(patch(calls).body.target_item, "11111111-1111-1111-1111-111111111111");
});
