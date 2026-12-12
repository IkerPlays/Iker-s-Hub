import test from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { LANGUAGES, pickLanguage, t } from "../web/i18n.js";
import { ORDER, TABLE } from "../web/langs.js";
import { isQr, readmeImages } from "../web/media.js";

const read = (file) => readFileSync(new URL(`../web/${file}`, import.meta.url), "utf8");

test("every text has all the languages, with the same blanks", () => {
  assert.deepEqual(ORDER, Object.keys(LANGUAGES).filter((code) => code !== "es"));
  for (const [key, values] of Object.entries(TABLE)) {
    assert.equal(values.length, ORDER.length, key);
    const blanks = key.match(/\{\d\}/g) || [];
    for (const value of values) {
      assert.ok(value, key);
      assert.deepEqual(value.match(/\{\d\}/g) || [], blanks, `${key} -> ${value}`);
    }
  }
});

test("every text the code asks for is in the table", () => {
  const missing = [];
  for (const file of ["app.js", "browse.js", "item.js", "account.js", "common.js"])
    for (const [, , text] of read(file).matchAll(/\bt\(\s*(["'])((?:(?!\1).)*)\1/g))
      if (!TABLE[text]) missing.push(`${file}: ${text}`);
  // the public parts written in the page itself; the admin's stay in Spanish
  const page = read("index.html").replace(/<section id="admin"[\s\S]*?<\/section>/, "").replace(/<head>[\s\S]*?<\/head>/, "");
  const same = new Set(["Iker's Hub", "3DS", "Admin"]);
  for (const [, raw] of page.replace(/<script[\s\S]*?<\/script>/g, "").matchAll(/>([^<>]+)</g)) {
    const text = raw.trim();
    if (text && !same.has(text) && !TABLE[text]) missing.push(`index.html: ${text}`);
  }
  assert.deepEqual(missing, []);
});

test("the browser's language is followed unless another was chosen", () => {
  assert.equal(pickLanguage("", ["fr-CA", "en"]), "fr");
  assert.equal(pickLanguage("ja", ["fr"]), "ja");
  assert.equal(pickLanguage("", ["gl-ES"]), "es");
  assert.equal(pickLanguage("", ["sv", "de-AT"]), "de");
  assert.equal(pickLanguage("xx", []), "en");
  assert.equal(t("Descargar {0}", "CIA"), "Descargar CIA");
});

test("pictures of QR codes are not screenshots", () => {
  assert.ok(isQr("https://x.test/docs/qr-latest-cia.png"));
  assert.ok(isQr("https://x.test/QRCode.png"));
  assert.ok(!isQr("https://x.test/squad.png"));
  assert.deepEqual(readmeImages('<img src="a.png" alt="QR code: latest"> ![Scan the QR](b.png) ![x](c.png)', "https://x.test/"),
    ["https://x.test/c.png"]);
});
