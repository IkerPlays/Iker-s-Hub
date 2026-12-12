// The front page, the two lists, favourites and an author's page.
import { CATEGORIES, approval, category, cover, el, favorites, icon, itemPath, number, picture, state } from "./common.js";
import { CATEGORY_ICONS, svg } from "./icons.js";
import { t } from "./i18n.js";

const ORDER = {
  name: (a, b) => a.name.localeCompare(b.name, "es"),
  popular: (a, b) => (b.count || 0) - (a.count || 0) || ORDER.name(a, b),
  recent: (a, b) => (b.updated || "").localeCompare(a.updated || "") || ORDER.name(a, b),
  rating: (a, b) => (b.likes - b.dislikes) - (a.likes - a.dislikes) || ORDER.popular(a, b),
};

// kept while moving around the site
const filters = { group: "all", category: "", text: "", sort: "popular" };

export function card(item, index = 0) {
  const liked = approval(item);
  const fact = (name, text) => el("span", {}, svg(name), text);
  const node = el("a", { className: "card", href: itemPath(item) },
    el("div", { className: "cover" },
      cover(item, item.screenshotSources?.[0]),
      item.official && el("span", { className: "tag", textContent: "Iker's" })),
    el("div", { className: "card-body" },
      icon(item),
      el("div", { className: "card-text" },
        el("h3", { textContent: item.name }),
        el("p", { className: "meta", textContent: item.author }),
        el("p", { className: "meta facts-line" },
          liked !== null && fact("like", `${liked}%`),
          fact("download", number(item.count)),
          item.category && fact(CATEGORY_ICONS[item.category], category(item.category))))));
  node.style.setProperty("--i", Math.min(index, 12));
  return node;
}

const grid = (items, empty) =>
  items.length ? el("div", { className: "grid" }, items.map(card)) : el("p", { className: "empty", textContent: empty });

function loading() {
  if (state.error)
    return el("p", { className: "empty", textContent: t("No se pudo cargar el catálogo. {0}", t(state.error)) });
  return el("div", { className: "grid" }, Array.from({ length: 6 }, () => el("div", { className: "card skeleton" })));
}

const heading = (tag, name, text) => el(tag, { className: "heading" }, svg(name), el("span", { textContent: text }));

// A row that scrolls, with round buttons instead of a scrollbar.
function scroller(items) {
  const row = el("div", { className: "row-scroll" }, items);
  const move = (way) => row.scrollBy({ left: way * row.clientWidth * 0.85, behavior: "smooth" });
  const before = el("button", { className: "arrow left", ariaLabel: t("Anterior"), onclick: () => move(-1) }, svg("left"));
  const after = el("button", { className: "arrow right", ariaLabel: t("Siguiente"), onclick: () => move(1) }, svg("right"));
  const draw = () => {
    before.hidden = row.scrollLeft < 8;
    after.hidden = row.scrollLeft > row.scrollWidth - row.clientWidth - 8;
  };
  row.addEventListener("scroll", draw, { passive: true });
  new ResizeObserver(draw).observe(row);
  return el("div", { className: "scroller" }, before, row, after);
}

function shelf(title, name, items, more) {
  if (!items.length) return null;
  return el("section", { className: "shelf reveal" },
    el("div", { className: "shelf-head" }, heading("h2", name, title),
      more && el("a", { className: "more", href: more }, t("Ver todo"), svg("right"))),
    scroller(items.slice(0, 12).map(card)));
}

// the big greeting, with a search that leads to the list
function intro(all) {
  const downloads = all.reduce((sum, item) => sum + (item.count || 0), 0);
  const used = Object.keys(CATEGORIES).filter((key) => all.some((item) => item.category === key));
  const search = el("form", { className: "big-search", onsubmit: (event) => {
    event.preventDefault();
    filters.text = search.elements.q.value;
    filters.category = "";
    search.dispatchEvent(new CustomEvent("go", { bubbles: true, detail: "/juegos" }));
  } }, svg("search"), el("input", { name: "q", type: "search", placeholder: t("Buscar"), ariaLabel: t("Buscar") }));
  return el("div", { className: "intro" },
    el("h1", { textContent: t("Juegos y apps para 3DS") }),
    el("p", { textContent: t("Homebrew de la comunidad, directo a tu consola.") }),
    search,
    el("div", { className: "counts" },
      el("span", { textContent: t("Publicados: {0}", number(all.length)) }),
      el("span", { textContent: t("Descargas: {0}", number(downloads)) })),
    used.length ? el("div", { className: "pills" }, used.map((key) =>
      el("a", { className: "pill", href: "/juegos", onclick: () => {
        filters.category = key;
        filters.text = "";
      } }, svg(CATEGORY_ICONS[key]), category(key)))) : null);
}

export function home() {
  if (!state.loaded) return [loading()];
  const all = state.catalog;
  if (!all.length) return [el("p", { className: "empty", textContent: t("Todavía no hay nada publicado.") })];
  const pick = all.find((item) => item.featured) || [...all].sort(ORDER.popular)[0];
  const banner = el("a", { className: "featured reveal", href: itemPath(pick) },
    pick.screenshotSources?.length ? picture(pick.screenshotSources[0], "featured-image") : null,
    el("div", { className: "featured-text" },
      el("span", { className: "tag", textContent: t("Destacado de la semana") }),
      el("div", { className: "head" }, icon(pick, "icon big"),
        el("div", {}, el("h2", { textContent: pick.name }), el("p", { textContent: pick.description })))));
  return [
    intro(all),
    banner,
    shelf(t("Populares"), "fire", [...all].sort(ORDER.popular)),
    shelf(t("Novedades"), "sparkle", [...all].sort(ORDER.recent)),
    shelf(t("Mejor valorados"), "like", all.filter((item) => item.likes).sort(ORDER.rating)),
    shelf(t("Juegos"), "game", all.filter((item) => item.type === "game").sort(ORDER.popular), "/juegos"),
    shelf(t("Apps"), "app", all.filter((item) => item.type === "app").sort(ORDER.popular), "/apps"),
  ];
}

const select = (label, value, options, onchange) => {
  const node = el("select", { ariaLabel: label, onchange: (event) => onchange(event.target.value) },
    options.map(([key, text]) => el("option", { value: key, textContent: text })));
  node.value = value;
  return node;
};

function matches(item) {
  if (filters.group !== "all" && item.official !== (filters.group === "iker")) return false;
  if (filters.category && item.category !== filters.category) return false;
  return `${item.name} ${item.author} ${item.description}`.toLowerCase().includes(filters.text.trim().toLowerCase());
}

export function list(type) {
  const title = heading("h1", type === "app" ? "app" : "game", t(type === "app" ? "Apps" : "Juegos"));
  if (!state.loaded) return [title, loading()];
  const results = el("div");
  const draw = () => {
    const found = state.catalog.filter((item) => item.type === type && matches(item)).sort(ORDER[filters.sort]);
    results.replaceChildren(
      el("p", { className: "meta", textContent: t("Resultados: {0}", number(found.length)) }),
      grid(found, t("No hay nada con esos filtros.")));
  };
  const change = (key) => (value) => {
    filters[key] = value;
    results.className = "still";
    draw();
  };
  const search = el("input", { type: "search", id: "list-search", placeholder: t("Buscar"), value: filters.text,
    ariaLabel: t("Buscar"), oninput: (event) => change("text")(event.target.value) });
  draw();
  return [
    title,
    el("div", { className: "filters" },
      search,
      select(t("Origen"), filters.group, [["all", t("Todos")], ["iker", "Iker's"], ["online", "Online"]], change("group")),
      select(t("Categoría"), filters.category,
        [["", t("Todas las categorías")], ...Object.keys(CATEGORIES).map((key) => [key, category(key)])], change("category")),
      select(t("Orden"), filters.sort, [["popular", t("Populares")], ["recent", t("Recientes")],
        ["rating", t("Mejor valorados")], ["name", t("Por nombre")]], change("sort"))),
    results,
  ];
}

export function favoritesPage() {
  const title = heading("h1", "star", t("Favoritos"));
  if (!state.loaded) return [title, loading()];
  const mine = favorites();
  return [title, el("p", { className: "meta", textContent: t("Se guardan en este navegador.") }),
    grid(state.catalog.filter((item) => mine.has(item.id)), t("Marca la estrella de un juego o app para verlo aquí."))];
}

const profiles = new Map(); // item id -> promise of /api/author

// the GitHub (or GitLab...) profile behind an author's projects
function profileOf(item) {
  if (!profiles.has(item.id)) {
    const answer = fetch(`/api/author?id=${item.id}`)
      .then((response) => (response.ok ? response.json() : null))
      .catch(() => null);
    profiles.set(item.id, answer);
    answer.then((value) => value || profiles.delete(item.id));
  }
  return profiles.get(item.id);
}

export function authorPage(name) {
  if (!state.loaded) return [loading()];
  const theirs = state.catalog.filter((item) => item.author.toLowerCase() === name.toLowerCase()).sort(ORDER.popular);
  const downloads = theirs.reduce((sum, item) => sum + (item.count || 0), 0);
  const face = el("span", { className: "profile-face" },
    el("span", { className: "icon big letter", textContent: name.slice(0, 1).toUpperCase() }));
  const about = el("div", { className: "profile-about" });
  const head = el("div", { className: "author-head" },
    face,
    el("div", {},
      el("h1", { textContent: theirs[0]?.author || name }),
      el("p", { className: "meta", textContent:
        `${t("Publicados: {0}", number(theirs.length))} · ${t("Descargas: {0}", number(downloads))}` }),
      about));
  const source = theirs.find((item) => item.repo);
  if (source) {
    profileOf(source).then((profile) => {
      if (!profile) return;
      if (profile.avatar) face.replaceChildren(picture(profile.avatar, "icon big round", profile.login));
      const out = (href, label, name_) =>
        el("a", { className: "chip", href, target: "_blank", rel: "noopener noreferrer" }, svg(name_), label);
      about.replaceChildren(
        ...[profile.bio && el("p", { textContent: profile.bio }),
          el("div", { className: "chips" },
            out(profile.url, `${profile.forge} · @${profile.login}`, "code"),
            profile.website && out(profile.website, t("Página web"), "external"),
            profile.followers !== null && el("span", { className: "chip", textContent: t("Seguidores: {0}", number(profile.followers)) }),
            profile.repos !== null && el("span", { className: "chip", textContent: t("Repositorios: {0}", number(profile.repos)) }))]
          .filter(Boolean));
    });
  }
  return [head, grid(theirs, t("No hay nada publicado con ese nombre."))];
}
