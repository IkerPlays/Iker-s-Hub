// The site's language: the one chosen here, or the browser's. The texts are
// written in Spanish in the code; the table has them in the others.
import { TABLE, ORDER } from "./langs.js";

export const LANGUAGES = {
  es: "Español", en: "English", fr: "Français", de: "Deutsch", it: "Italiano", pt: "Português",
  ca: "Català", nl: "Nederlands", pl: "Polski", ru: "Русский", ja: "日本語", zh: "中文",
};
const KEY = "ikershub.idioma";

export function pickLanguage(chosen, browser = []) {
  if (Object.hasOwn(LANGUAGES, chosen || "")) return chosen;
  for (const tag of browser) {
    const code = String(tag).toLowerCase().split("-")[0];
    // Galician and Basque speakers read Spanish; a regional tag keeps its language
    if (code === "gl" || code === "eu") return "es";
    if (Object.hasOwn(LANGUAGES, code)) return code;
  }
  return "en";
}

export function chosenLanguage() {
  try {
    return localStorage.getItem(KEY) || "";
  } catch {
    return "";
  }
}

const hasPage = typeof document !== "undefined";
export const lang = hasPage ? pickLanguage(chosenLanguage(), navigator.languages || [navigator.language]) : "es";

export function t(text, ...values) {
  const translated = lang === "es" ? text : TABLE[text]?.[ORDER.indexOf(lang)] || text;
  return translated.replace(/\{(\d)\}/g, (all, i) => values[i] ?? all);
}

// "" = follow the browser. Reloading redraws everything in the new language.
export function setLanguage(code) {
  try {
    if (code) localStorage.setItem(KEY, code);
    else localStorage.removeItem(KEY);
  } catch {
    // without storage the browser's language stays
  }
  location.reload();
}

// the parts that are written in index.html
export function translatePage(root = document.body) {
  document.documentElement.lang = lang;
  if (lang === "es") return;
  const walker = document.createTreeWalker(root, NodeFilter.SHOW_TEXT);
  for (let node = walker.nextNode(); node; node = walker.nextNode()) {
    const text = node.textContent.trim();
    if (TABLE[text]) node.textContent = node.textContent.replace(text, t(text));
  }
  for (const element of root.querySelectorAll("[placeholder], [aria-label]")) {
    for (const name of ["placeholder", "aria-label"]) {
      const text = element.getAttribute(name);
      if (text && TABLE[text]) element.setAttribute(name, t(text));
    }
  }
}
