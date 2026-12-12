// The front page, the two lists, favourites and an author's page.
import { CATEGORIES, approval, el, favorites, icon, itemPath, picture, plural, state } from "./common.js";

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
  const node = el("a", { className: "card", href: itemPath(item) },
    el("div", { className: "cover" },
      item.screenshotSources?.length ? picture(item.screenshotSources[0], "cover-image") : icon(item, "cover-icon"),
      item.official && el("span", { className: "tag", textContent: "Iker's" })),
    el("div", { className: "card-body" },
      icon(item),
      el("div", { className: "card-text" },
        el("h3", { textContent: item.name }),
        el("p", { className: "meta", textContent: item.author }),
        el("p", { className: "meta", textContent:
          [liked === null ? "" : `👍 ${liked}%`, `⬇ ${(item.count || 0).toLocaleString("es")}`, CATEGORIES[item.category]]
            .filter(Boolean).join("  ·  ") }))));
  node.style.setProperty("--i", Math.min(index, 12));
  return node;
}

const grid = (items, empty) =>
  items.length ? el("div", { className: "grid" }, items.map(card)) : el("p", { className: "empty", textContent: empty });

function loading() {
  if (state.error) return el("p", { className: "empty", textContent: `No se pudo cargar el catálogo. ${state.error}` });
  return el("div", { className: "grid" }, Array.from({ length: 6 }, () => el("div", { className: "card skeleton" })));
}

function shelf(title, items, more) {
  if (!items.length) return null;
  return el("section", { className: "shelf" },
    el("div", { className: "shelf-head" }, el("h2", { textContent: title }),
      more && el("a", { href: more, textContent: "Ver todo →" })),
    el("div", { className: "row-scroll" }, items.slice(0, 12).map(card)));
}

export function home() {
  if (!state.loaded) return [loading()];
  const all = state.catalog;
  const pick = all.find((item) => item.featured) || [...all].sort(ORDER.popular)[0];
  const banner = pick && el("a", { className: "featured", href: itemPath(pick) },
    pick.screenshotSources?.length ? picture(pick.screenshotSources[0], "featured-image") : null,
    el("div", { className: "featured-text" },
      el("span", { className: "tag", textContent: "Destacado de la semana" }),
      el("div", { className: "head" }, icon(pick, "icon big"),
        el("div", {}, el("h2", { textContent: pick.name }), el("p", { textContent: pick.description })))));
  if (!all.length) return [el("p", { className: "empty", textContent: "Todavía no hay nada publicado." })];
  return [
    banner,
    shelf("Populares", [...all].sort(ORDER.popular)),
    shelf("Novedades", [...all].sort(ORDER.recent)),
    shelf("Mejor valorados", all.filter((item) => item.likes).sort(ORDER.rating)),
    shelf("Juegos", all.filter((item) => item.type === "game").sort(ORDER.popular), "/juegos"),
    shelf("Apps", all.filter((item) => item.type === "app").sort(ORDER.popular), "/apps"),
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
  const title = el("h1", { textContent: type === "app" ? "Apps" : "Juegos" });
  if (!state.loaded) return [title, loading()];
  const results = el("div");
  const draw = () => {
    const found = state.catalog.filter((item) => item.type === type && matches(item)).sort(ORDER[filters.sort]);
    results.replaceChildren(
      el("p", { className: "meta", textContent: plural(found.length, "resultado", "resultados") }),
      grid(found, "No hay nada con esos filtros."));
  };
  const change = (key) => (value) => {
    filters[key] = value;
    results.className = "still";
    draw();
  };
  const search = el("input", { type: "search", id: "list-search", placeholder: "Buscar", value: filters.text,
    ariaLabel: "Buscar", oninput: (event) => change("text")(event.target.value) });
  draw();
  return [
    title,
    el("div", { className: "filters" },
      search,
      select("Origen", filters.group, [["all", "Todos"], ["iker", "Iker's"], ["online", "Online"]], change("group")),
      select("Categoría", filters.category, [["", "Todas las categorías"], ...Object.entries(CATEGORIES)], change("category")),
      select("Orden", filters.sort, [["popular", "Populares"], ["recent", "Recientes"], ["rating", "Mejor valorados"], ["name", "Por nombre"]],
        change("sort"))),
    results,
  ];
}

export function favoritesPage() {
  const title = el("h1", { textContent: "Favoritos" });
  if (!state.loaded) return [title, loading()];
  const mine = favorites();
  return [title, el("p", { className: "meta", textContent: "Se guardan en este navegador." }),
    grid(state.catalog.filter((item) => mine.has(item.id)), "Marca la estrella de un juego o app para verlo aquí.")];
}

export function authorPage(name) {
  if (!state.loaded) return [loading()];
  const theirs = state.catalog.filter((item) => item.author.toLowerCase() === name.toLowerCase()).sort(ORDER.popular);
  const downloads = theirs.reduce((sum, item) => sum + (item.count || 0), 0);
  return [
    el("div", { className: "author-head" },
      el("span", { className: "icon big letter", textContent: name.slice(0, 1).toUpperCase() }),
      el("div", {}, el("h1", { textContent: theirs[0]?.author || name }),
        el("p", { className: "meta", textContent:
          `${plural(theirs.length, "publicación", "publicaciones")} · ${plural(downloads, "descarga", "descargas")}` }))),
    grid(theirs, "No hay nada publicado con ese nombre."),
  ];
}

