import test from "node:test";
import assert from "node:assert/strict";
import { cleanRepo, lookupRepo, releaseApi } from "../web/forges.js";
import { buildCatalog } from "../netlify/lib/catalog.mjs";
import { cleanSubmission } from "../netlify/lib/submissions.mjs";

test("what people paste becomes the stored form", () => {
  const cases = {
    "ana/juego": "ana/juego",
    "https://github.com/ana/juego.git": "ana/juego",
    "https://github.com/ana/juego/releases/latest": "ana/juego",
    "git@github.com:ana/juego.git": "ana/juego",
    "https://gitlab.com/grupo/sub/juego/-/releases": "gitlab.com/grupo/sub/juego",
    "git@gitlab.com:ana/juego.git": "gitlab.com/ana/juego",
    "https://codeberg.org/ana/juego/releases": "codeberg.org/ana/juego",
    "Codeberg.org/ana/juego/": "codeberg.org/ana/juego",
    "https://www.gitea.com/ana/juego?x=1": "gitea.com/ana/juego",
    "https://evil.test/ana/juego": "",
    "https://gitlab.com.evil.test/ana/juego": "",
    "https://gitlab.com/solo": "",
    "ana/..": "",
    "gitlab.com/a/../b": "",
    "": "",
  };
  for (const [input, want] of Object.entries(cases)) assert.equal(cleanRepo(input), want, input);
});

test("each forge is asked its own way, and only GitHub sees the token", async () => {
  const seen = [];
  const gitlab = {
    tag_name: "v2", description: "Cosas", released_at: "2026-12-01T00:00:00Z",
    assets: { links: [
      { name: "Juego para 3DS", url: "https://gitlab.com/api/v4/x/juego.cia" },
      { name: "icon", url: "https://gitlab.com/a/b/uploads/icon.png" },
    ] },
  };
  const gitea = { tag_name: "v3", assets: [{ name: "a.3dsx", browser_download_url: "https://codeberg.org/a.3dsx", size: 9 }] };
  const fetch = async (url, options) => {
    if (options.method !== "HEAD") seen.push([url, options.headers.Authorization || ""]);
    else assert.equal(options.headers.Authorization, undefined);
    return Response.json(url.includes("gitlab") ? gitlab : gitea);
  };
  const row = (id, github_repo) => ({ id, type: "game", name: id, author: "a", github_repo, version: "" });
  const [one, two] = await buildCatalog(
    [row("1", "gitlab.com/g/s/juego"), row("2", "codeberg.org/a/b")],
    { fetch, token: "secreto", origin: "https://hub.test", media: false });

  assert.deepEqual(seen.map(([url]) => url).sort(), [
    "https://codeberg.org/api/v1/repos/a/b/releases/latest",
    "https://gitlab.com/api/v4/projects/g%2Fs%2Fjuego/releases/permalink/latest",
  ]);
  assert.ok(seen.every(([, auth]) => auth === ""));
  assert.equal(one.version, "v2");
  assert.equal(one.notes, "Cosas");
  assert.deepEqual(one.downloads, [{ format: "cia", url: "https://gitlab.com/api/v4/x/juego.cia", size: 0 }]);
  assert.match(one.icon, /icon\.png/);
  assert.deepEqual(two.downloads, [{ format: "3dsx", url: "https://codeberg.org/a.3dsx", size: 9 }]);
  assert.equal(releaseApi("ana/j"), "https://api.github.com/repos/ana/j/releases/latest");
});

test("the form learns the name, author, description and release", async () => {
  const fetch = async (url) => url.endsWith("/latest")
    ? new Response("", { status: 404 })
    : Response.json({ name: "mi-juego", namespace: { name: "Ana" }, description: " Hola " });
  assert.deepEqual(await lookupRepo("gitlab.com/ana/mi-juego", fetch),
    { name: "mi juego", author: "Ana", description: "Hola", version: "", files: [] });
});

test("a proposal accepts any of the forges", () => {
  const base = { type: "game", name: "a", author: "b" };
  assert.equal(cleanSubmission({ ...base, github_repo: "https://gitlab.com/a/b.git" }).row.github_repo, "gitlab.com/a/b");
  assert.ok(cleanSubmission({ ...base, github_repo: "https://bitbucket.org/a/b" }).error);
});
