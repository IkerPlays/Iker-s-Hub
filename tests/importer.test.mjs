import test from "node:test";
import assert from "node:assert/strict";
import { plan, send, toRow } from "../web/importer.js";
import { buildCatalog } from "../netlify/lib/catalog.mjs";

const categories = ["platform", "utility"];
const base = { type: "game", name: "Uno", author: "A", github_repo: "https://github.com/a/uno" };

test("an entry is cleaned and held to the rules of the database", () => {
  const { row } = toRow({ ...base, name: ` ${"n".repeat(80)} `, category: "nope", official: true,
    icon_url: "https://evil.test/i.png", cia_url: "javascript:alert(1)" }, categories);
  assert.equal(row.github_repo, "a/uno");
  assert.equal(row.name.length, 60);
  assert.equal(row.category, "");
  assert.equal(row.official, false);
  assert.equal(row.icon_url, null);
  assert.equal(row.cia_url, null);
  assert.ok(toRow({ ...base, type: "firm" }, categories).problem);
  assert.ok(toRow({ type: "app", name: "x", author: "y" }, categories).problem);
  assert.ok(toRow(null, categories).problem);
});

test("what is already published or repeated is left out", () => {
  const source = JSON.stringify({ items: [base, base, { ...base, name: "Dos", github_repo: "a/dos" }, { name: "mal" }] });
  const result = plan(source, [{ type: "game", name: "DOS", author: "a", github_repo: "z/z" }], categories);
  assert.deepEqual(result.rows.map((row) => row.name), ["Uno"]);
  assert.equal(result.repeated, 2);
  assert.equal(result.problems.length, 1);
  assert.throws(() => plan("{}", [], categories), /lista/);
});

test("one refused entry does not lose the rest, nor a database without categories", async () => {
  const rows = ["a", "b", "c"].map((name) => ({ name, category: "" }));
  const taken = [];
  const insert = async (group) => {
    if ("category" in group[0]) return { message: "Could not find the 'category' column of 'items'" };
    if (group.some((row) => row.name === "b")) return { message: "duplicate" };
    taken.push(...group.map((row) => row.name));
    return null;
  };
  const result = await send(rows, insert);
  assert.deepEqual(taken, ["a", "c"]);
  assert.equal(result.done, 2);
  assert.deepEqual(result.failed, ["b: duplicate"]);
  assert.equal(result.plain, true);
});

test("when there is no time left the list still comes, with the given downloads", async () => {
  let asked = 0;
  const rows = [{ id: "1", type: "game", name: "Uno", author: "A", github_repo: "slow/repo",
    cia_url: "https://x.test/a.cia" }];
  const items = await buildCatalog(rows, { budget: 0, fetch: async () => { asked++; throw new Error(); } });
  assert.equal(asked, 0);
  assert.equal(items[0].downloads[0].url, "https://x.test/a.cia");
  assert.equal(items[0].version, "");
});
