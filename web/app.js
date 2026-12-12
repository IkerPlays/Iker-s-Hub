// Addresses, and which view each one shows.
import { $, itemPath, notice, state } from "./common.js";
import { authorPage, favoritesPage, home, list } from "./browse.js";
import { itemPage } from "./item.js";
import { startAccounts } from "./account.js";
import { svg } from "./icons.js";
import { LANGUAGES, chosenLanguage, setLanguage, t, translatePage } from "./i18n.js";

const TITLE = "Iker's Hub";
// these are already in the page; the rest are drawn when visited
const FIXED = { "/proponer": "submit", "/admin": "admin", "/cuenta": "account" };

function view(path) {
  const [, section, name] = path.split("/").map((part) => {
    try {
      return decodeURIComponent(part);
    } catch {
      return part;
    }
  });
  if (!section) return { nodes: home(), title: t("Juegos y apps para 3DS") };
  if (section === "juegos") return { nodes: list("game"), title: t("Juegos") };
  if (section === "apps") return { nodes: list("app"), title: t("Apps") };
  if (section === "favoritos") return { nodes: favoritesPage(), title: t("Favoritos") };
  if (section === "autor" && name) return { nodes: authorPage(name), title: name };
  if ((section === "juego" || section === "app") && name && state.loaded) {
    const item = state.catalog.find((entry) => entry.slug === name || entry.id === name);
    if (item) return { nodes: itemPage(item), title: item.name };
  }
  if ((section === "juego" || section === "app") && !state.loaded) return { nodes: home(), title: "" };
  return { nodes: [Object.assign(document.createElement("p"), { className: "empty", textContent: t("Eso ya no está en el catálogo.") })], title: "" };
}

function render({ keepScroll = false } = {}) {
  const path = location.pathname.replace(/\/+$/, "") || "/";
  const fixed = FIXED[path];
  for (const section of document.querySelectorAll("main > section")) section.hidden = section.id !== (fixed || "page");
  for (const link of document.querySelectorAll("nav a")) link.classList.toggle("active", link.pathname === path);
  if (fixed) {
    document.title = `${$(`#${fixed} h2`)?.textContent || TITLE} · ${TITLE}`;
    return;
  }
  const { nodes, title } = view(path);
  const page = $("#page");
  page.replaceChildren(...nodes.flat().filter(Boolean));
  reveal(page);
  page.classList.remove("enter");
  void page.offsetWidth;
  page.classList.add("enter");
  document.title = title ? `${title} · ${TITLE}` : TITLE;
  if (!keepScroll) scrollTo(0, 0);
}

// sections appear as they are scrolled to
const seen = "IntersectionObserver" in window && new IntersectionObserver((entries) => {
  for (const entry of entries) {
    if (!entry.isIntersecting) continue;
    entry.target.classList.add("seen");
    seen.unobserve(entry.target);
  }
}, { rootMargin: "0px 0px -40px" });
let drawnPath = "";
function reveal(page) {
  // a redraw of the same page (new data, signing in) must not blink
  const again = drawnPath === location.pathname;
  drawnPath = location.pathname;
  for (const node of page.querySelectorAll(".reveal")) {
    if (again || !seen) node.classList.add("seen");
    else seen.observe(node);
  }
}

const picker = $("#language");
picker.append(new Option(t("Automático"), ""), ...Object.entries(LANGUAGES).map(([code, name]) => new Option(name, code)));
picker.value = chosenLanguage();
picker.addEventListener("change", () => setLanguage(picker.value));
$("#language-icon").append(svg("globe"));
addEventListener("go", (event) => go(event.detail));
translatePage();

export function go(path) {
  if (path !== location.pathname) history.pushState(null, "", path);
  notice("");
  render();
}

// links inside the site change the page without loading it again
document.addEventListener("click", (event) => {
  const link = event.target.closest("a");
  if (!link || event.defaultPrevented || event.button || event.ctrlKey || event.metaKey || event.shiftKey) return;
  if (link.target || link.origin !== location.origin || link.pathname.startsWith("/api/") || !link.getAttribute("href")?.startsWith("/"))
    return;
  event.preventDefault();
  go(link.pathname);
});
addEventListener("popstate", () => render());

let shown = "";
async function loadCatalog() {
  try {
    const response = await fetch("/api/catalog.json");
    const body = await response.json();
    if (!response.ok) throw new Error(body.error);
    state.catalog = body.items;
    state.error = "";
    state.loaded = true;
  } catch (error) {
    state.error = error.message;
  }
  const now = JSON.stringify(state.catalog) + state.error;
  if (now === shown) return;
  shown = now;
  // links shared before the pages had their own address
  const old = location.hash.match(/^#\/item\/([\w-]+)$/)?.[1];
  const item = old && state.catalog.find((entry) => entry.id === old);
  if (item) history.replaceState(null, "", itemPath(item));
  render({ keepScroll: true });
}

render();
loadCatalog();
startAccounts({ reload: loadCatalog, go, signedIn: () => render({ keepScroll: true }) })
  .catch((error) => notice(error.message));
