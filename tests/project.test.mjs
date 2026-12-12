import test from "node:test";
import assert from "node:assert/strict";
import { normalizeRelease } from "../web/forges.js";
import { chooseMedia, funding, readmeImages } from "../web/media.js";
import { listVersions, projectDetails } from "../netlify/lib/project.mjs";
import { buildCatalog, latestRelease, slugify } from "../netlify/lib/catalog.mjs";

const BASE = "https://raw.githubusercontent.com/a/b/main/";

test("pictures are found in folders and README, without badges", () => {
  const markdown = `![build](https://img.shields.io/badge/x.svg) ![foto](docs/en juego.png)
    <img src="https://github.com/a/b/blob/main/pic/dos.png"> ![x](javascript:alert(1)) ![logo](logo.png)`;
  const media = chooseMedia(
    ["logo.png", "assets/icon.png", "screenshots/2.png", "screenshots/10.png", "vendor/x/screenshot.png", "a.c"],
    BASE, markdown.replace("docs/en juego.png", "docs/juego.png"));
  assert.equal(media.icon, `${BASE}assets/icon.png`);
  assert.deepEqual(media.screenshots, [
    `${BASE}screenshots/2.png`, `${BASE}screenshots/10.png`, `${BASE}docs/juego.png`,
    "https://github.com/a/b/raw/main/pic/dos.png",
  ]);
  assert.deepEqual(readmeImages("![a](http://insecure.test/a.png)", BASE), []);
});

test("FUNDING.yml turns into links, and junk is ignored", () => {
  const found = funding("github: [ana, bob] # equipo\nko_fi: ana\npatreon:\ncustom:\n  - https://ana.test/donar\n  - javascript:alert(1)\n");
  assert.deepEqual(found.map((f) => f.url), ["https://github.com/sponsors/ana", "https://github.com/sponsors/bob",
    "https://ko-fi.com/ana", "https://ana.test/donar"]);
});

test("a project brings releases, readme, funding and owner", async () => {
  const answers = {
    "/repos/a/b": { description: "d", stargazers_count: 3, default_branch: "main", owner: { login: "a", avatar_url: "https://x/a" } },
    "/releases?per_page=30": [{ tag_name: "v2", assets: [{ name: "j.cia", browser_download_url: "https://github.com/j.cia", size: 5, download_count: 7 }] },
      { tag_name: "borrador", draft: true, assets: [] }],
    "/git/trees/main?recursive=1": { tree: [{ type: "blob", path: "README.md" }, { type: "blob", path: ".github/FUNDING.yml" }] },
    "/languages": { C: 10 },
    "/contributors?per_page=12": [{ login: "a", type: "User" }, { login: "robot", type: "Bot" }],
  };
  const fetch = async (url, options) => {
    if (url.startsWith(BASE)) {
      assert.equal(options.headers.Authorization, undefined);
      return new Response(url.endsWith("README.md") ? "# Hola" : "github: ana");
    }
    const tail = url.replace("https://api.github.com/repos/a/b", "");
    const body = answers[tail || "/repos/a/b"];
    return body ? Response.json(body) : new Response("", { status: 404 });
  };
  const project = await projectDetails("a/b", { fetch, token: "t" });
  assert.equal(project.stars, 3);
  assert.equal(project.releases.length, 1);
  assert.equal(project.releases[0].assets[0].downloads, 7);
  assert.equal(project.readme, "# Hola");
  assert.equal(project.funding[0].url, "https://github.com/sponsors/ana");
  assert.deepEqual(project.contributors.map((c) => c.name), ["a"]);
});

test("every entry gets its own address and one is the weekly pick", async () => {
  assert.equal(slugify("¡Súper Juego 2!"), "super-juego-2");
  const row = (id, name, more) => ({ id, type: "game", name, author: "a", cia_url: "https://x/a.cia", ...more });
  const items = await buildCatalog([
    row("bbbb1111", "Juego", { created_at: "2026-02-01", featured_at: "2026-12-01" }),
    row("aaaa2222", "Juego", { created_at: "2026-01-01", featured_at: "2026-11-01", likes: 4 }),
  ], { fetch: async () => assert.fail("nothing to ask") });
  assert.deepEqual(items.map((i) => [i.slug, i.featured]), [["juego-bbbb", true], ["juego", false]]);
  assert.equal(items[1].likes, 4);
});

test("files attached to a GitLab release text are found and measured", async () => {
  const hex = "0123456789abcdef0123456789abcdef";
  const release = {
    tag_name: "v1", released_at: "2026-12-01T00:00:00Z",
    description: `Descarga [aquí](/uploads/${hex}/mi%20juego.cia)\nhttps://gitlab.com/g/j/uploads/${hex}/b.3dsx\n` +
      `[fuera](https://malo.test/uploads/${hex}/c.cia) /uploads/${hex}/notas.txt`,
    assets: { links: [] },
  };
  const heads = [];
  const fetch = async (url, options) => {
    if (options.method === "HEAD") {
      heads.push(url);
      return new Response(null, { headers: { "content-length": "1234", "content-type": "application/octet-stream" } });
    }
    return Response.json(release);
  };
  const [item] = await buildCatalog([{ id: "1", type: "game", name: "j", author: "a", github_repo: "gitlab.com/g/j" }],
    { fetch, media: false });
  assert.deepEqual(item.downloads, [
    { format: "cia", url: `https://gitlab.com/g/j/uploads/${hex}/mi%20juego.cia`, size: 1234 },
    { format: "3dsx", url: `https://gitlab.com/g/j/uploads/${hex}/b.3dsx`, size: 1234 },
  ]);
  assert.equal(heads.length, 2);
  assert.match(normalizeRelease("gitlab.com/g/j", release).body, /\]\(https:\/\/gitlab\.com\/g\/j\/uploads\//);
});

test("an unchanged GitHub release is not read again", async () => {
  const asked = [];
  const fetch = async (url, options) => {
    asked.push(options.headers["If-None-Match"] || "");
    return asked.length === 1
      ? Response.json({ tag_name: "v9", assets: [] }, { headers: { etag: '"x"' } })
      : new Response(null, { status: 304 });
  };
  const first = await latestRelease("a/etag", { fetch, token: "t", now: 0 });
  const second = await latestRelease("a/etag", { fetch, token: "t", now: 200_000 });
  assert.equal(second.tag_name, "v9");
  assert.equal(second, first);
  assert.deepEqual(asked, ["", '"x"']);
});

test("the versions of a project: what can be installed, written as the catalog does", async () => {
  const release = (tag, names, extra = {}) => ({ tag_name: tag, published_at: "2026-05-06T10:00:00Z",
    assets: names.map((name) => ({ name, browser_download_url: `https://github.com/a/b/releases/download/${tag}/${name}`, size: 7 })), ...extra });
  const list = [release("v2", ["a.cia", "a.3dsx"]), release("v1.5", ["src.zip"]), release("v1", ["a.3dsx"]),
    release("v3", ["a.cia"], { draft: true })];
  const found = await listVersions("a/b", { fetch: async () => ({ ok: true, status: 200, json: async () => list }) });
  assert.deepEqual(found.map((v) => v.version), ["v2", "v1"]);
  assert.equal(found[0].date, "2026-05-06");
  assert.deepEqual(found[0].downloads.map((d) => d.format), ["cia", "3dsx"]);
  assert.equal(found[1].downloads[0].size, 7);
});
