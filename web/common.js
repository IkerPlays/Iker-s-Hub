// What every view of the web shares.
import { lang, t } from "./i18n.js";

export const $ = (selector) => document.querySelector(selector);

// Everything from the database is added as text, never as HTML.
export function el(tag, props = {}, ...children) {
  const node = Object.assign(document.createElement(tag), props);
  node.append(...children.flat().filter((child) => child || child === 0));
  return node;
}

export function notice(text) {
  const box = $("#notice");
  box.textContent = text || "";
  box.hidden = !text;
}

// filled in once the page knows who is looking
export const state = { catalog: [], loaded: false, error: "", db: null, user: null, isAdmin: false };

export const CATEGORIES = {
  action: "Acción", adventure: "Aventura", platform: "Plataformas", puzzle: "Puzles", racing: "Carreras",
  rpg: "Rol", strategy: "Estrategia", sports: "Deportes", emulator: "Emuladores", utility: "Utilidades",
  media: "Multimedia", other: "Otros",
};

export const itemPath = (item) => `/${item.type === "app" ? "app" : "juego"}/${item.slug || item.id}`;
export const authorPath = (name) => `/autor/${encodeURIComponent(name)}`;

// favourites stay in this browser; no account needed
const KEY = "ikershub.favoritos";
export function favorites() {
  try {
    return new Set(JSON.parse(localStorage.getItem(KEY)) || []);
  } catch {
    return new Set();
  }
}
export function toggleFavorite(id) {
  const all = favorites();
  if (!all.delete(id)) all.add(id);
  try {
    localStorage.setItem(KEY, JSON.stringify([...all]));
  } catch {
    // private windows may refuse to save
  }
  return all.has(id);
}

export const size = (bytes) =>
  !bytes ? "" : bytes < 1024 * 1024 ? `${Math.max(1, Math.round(bytes / 1024))} KB` : `${(bytes / 1048576).toFixed(1)} MB`;

export const day = (iso) =>
  iso ? new Date(iso).toLocaleDateString(lang, { day: "numeric", month: "short", year: "numeric" }) : "";

export const number = (n) => (n || 0).toLocaleString(lang);

export const category = (key) => (CATEGORIES[key] ? t(CATEGORIES[key]) : "");

// null while nobody has voted
export function approval(item) {
  const votes = (item.likes || 0) + (item.dislikes || 0);
  return votes ? Math.round((100 * (item.likes || 0)) / votes) : null;
}

export function picture(src, className, alt = "") {
  if (!src) return null;
  const img = el("img", { className: `fade ${className}`, alt, loading: "lazy", referrerPolicy: "no-referrer" });
  img.addEventListener("load", () => img.classList.add("in"));
  img.addEventListener("error", () => img.classList.add("broken"));
  img.src = src;
  return img;
}

// the first letter stands in for a missing icon
export function icon(item, className = "icon") {
  const letter = () => el("span", { className: `${className} letter`, textContent: item.name.slice(0, 1).toUpperCase() });
  if (!item.iconSource) return letter();
  const img = picture(item.iconSource, className);
  img.addEventListener("error", () => img.replaceWith(letter()));
  return img;
}

// Always the same colour for the same name.
const hue = (name) => [...name].reduce((sum, c) => (sum * 31 + c.codePointAt(0)) % 360, 7);

export function placeholder(item) {
  const node = el("div", { className: "placeholder" }, el("span", { textContent: item.name }));
  node.style.setProperty("--h", hue(item.name));
  return node;
}

// A picture over the placeholder, which stays if the picture never arrives.
export function cover(item, src, className = "cover-image") {
  const under = placeholder(item);
  if (!src) return [under];
  const img = picture(src, className);
  img.addEventListener("load", () => under.classList.add("gone"));
  return [under, img];
}

export async function run(query) {
  const { data, error } = await query;
  if (error) {
    notice(t(error.message));
    return null;
  }
  return data ?? true;
}

export async function api(path, body) {
  const { data } = await state.db.auth.getSession();
  const response = await fetch(path, {
    method: "POST",
    headers: { "Content-Type": "application/json", Authorization: `Bearer ${data.session?.access_token}` },
    body: JSON.stringify(body),
  });
  const result = await response.json().catch(() => ({}));
  if (!response.ok) {
    notice(result.error ? t(result.error) : `Error ${response.status}`);
    return null;
  }
  return result;
}
