// Accounts, the proposal form and the admin page.
import { $, CATEGORIES, api, category, day, el, itemPath, notice, run, state } from "./common.js";
import { t } from "./i18n.js";
import { PICTURE_URL, cleanRepo, lookupRepo, parseRepo } from "./forges.js";
import { MAX_FILE, plan, send } from "./importer.js";

// given by app.js: reload the catalog, and go to a page
let hooks = { reload: async () => {}, go: () => {} };

/* ---- accounts, proposals and review ---- */

let editing = null; // admin: the entry being edited
let target = null; // author: the entry a proposal wants to change
let proposalEdit = null; // the pending or rejected proposal being corrected
const form = $("#item-form");
const STATUS = { pending: "Pendiente", approved: "Publicado", rejected: "Rechazado" };
const REPOSITORY = "https://github.com/IkerPlays/Iker-s-Hub";
const FIELDS = ["type", "name", "author", "description", "github_repo", "cia_url", "dsx_url", "version", "icon_url", "category"];

// What the repository says about itself fills the form. Anything the person
// wrote themselves is never replaced.
const description = form.elements.description;
const ASK_DESCRIPTION = "Este repositorio no tiene descripción: escribe una.";
const AUTOMATIC = ["name", "author", "description", "version"];
let filled = {}; // what was put there automatically
let lookup = { repo: "", answer: null };

const repoName = () => cleanRepo(form.elements.github_repo.value);

// GitHub answers the browser; the others are asked through the server.
async function askForge(repo) {
  if (parseRepo(repo).kind === "github") return lookupRepo(repo);
  const response = await fetch(`/api/repo?repo=${encodeURIComponent(repo)}`);
  return response.ok ? response.json() : null;
}

// null = it could not say (wrong name, private, too many requests)
function repoInfo(repo) {
  if (repo !== lookup.repo || !lookup.answer) {
    const answer = askForge(repo).catch(() => null);
    lookup = { repo, answer };
    answer.then((info) => {
      if (!info && lookup.answer === answer) lookup.answer = null; // ask again next time
    });
  }
  return lookup.answer;
}

function clearFilled() {
  filled = {};
  description.placeholder = "";
  $("#repo-note").textContent = "";
}

function releaseNote(info) {
  if (!info.files) return "";
  if (!info.files.length)
    return t("Este repositorio no tiene ningún release con .cia o .3dsx: no habrá descarga hasta que lo tenga.");
  return `Release ${info.version}: ${info.files.join(", ")}`;
}

async function fillFromRepo() {
  const repo = repoName();
  // what came from the previous repository goes away
  for (const name of AUTOMATIC) {
    const field = form.elements[name];
    if (filled[name] !== undefined && field.value === filled[name]) field.value = "";
  }
  clearFilled();
  if (!repo) return null;
  const info = await repoInfo(repo);
  // the repository may have changed while it answered
  if (!info || repo !== repoName()) return info;
  for (const name of AUTOMATIC) {
    const field = form.elements[name];
    if (field.value.trim() || !info[name]) continue;
    field.value = filled[name] = info[name].slice(0, field.maxLength);
  }
  if (!info.description && !description.value.trim()) description.placeholder = t(ASK_DESCRIPTION);
  $("#repo-note").textContent = releaseNote(info);
  return info;
}
form.elements.github_repo.addEventListener("change", fillFromRepo);

const formTitle = () => t(state.isAdmin ? "Publicar un juego o app" : "Proponer un juego o app");

function resetForm() {
  editing = null;
  target = null;
  proposalEdit = null;
  form.reset();
  $("#official-row").hidden = !state.isAdmin;
  clearFilled();
  $("#cancel-edit").hidden = true;
  $("#form-title").textContent = formTitle();
  $("#send").textContent = t(state.isAdmin ? "Publicar" : "Enviar propuesta");
}
$("#cancel-edit").addEventListener("click", resetForm);

function fillForm(row) {
  hooks.go("/proponer");
  resetForm();
  for (const name of FIELDS) form.elements[name].value = row[name] ?? "";
  form.elements.screenshots.value = (row.screenshots || []).join("\n");
  form.elements.official.checked = row.official;
  $("#cancel-edit").hidden = false;
}

function edit(row) {
  fillForm(row);
  editing = row;
  $("#form-title").textContent = t("Editar: {0}", row.name);
  $("#send").textContent = t("Guardar");
  form.scrollIntoView();
}

function proposeChange(row) {
  fillForm(row);
  target = row;
  $("#form-title").textContent = t("Cambios a: {0}", row.name);
  $("#send").textContent = t("Proponer cambios");
  form.scrollIntoView();
}

function editProposal(row) {
  fillForm(row);
  proposalEdit = row;
  $("#official-row").hidden = true;
  $("#form-title").textContent = t("Editar propuesta: {0}", row.name);
  $("#send").textContent = t(row.status === "rejected" ? "Enviar de nuevo" : "Guardar cambios");
  form.scrollIntoView();
}

const editButton = (row) =>
  el("button", { textContent: t(row.status === "rejected" ? "Corregir y reenviar" : "Editar"), onclick: () => editProposal(row) });

function describe(row, ...extra) {
  const source = row.github_repo || row.cia_url || row.dsx_url;
  const line = [t(STATUS[row.status]), t(row.type === "game" ? "Juego" : "App"), row.author].join(" · ");
  return el("li", {},
    el("strong", { textContent: row.name }),
    el("div", { className: "meta", textContent: line }),
    el("div", { className: "meta", textContent: source }),
    ...extra);
}

const issueLink = (row) =>
  row.issue_number &&
  el("a", { href: `${REPOSITORY}/issues/${row.issue_number}`, textContent: `Issue #${row.issue_number}`, rel: "noopener" });

const pageOf = (id) => {
  const item = state.catalog.find((entry) => entry.id === id);
  return item ? itemPath(item) : "/";
};

function owned(row) {
  return describe(row,
    el("div", { className: "row" },
      el("button", { textContent: t("Proponer cambios"), onclick: () => proposeChange(row) }),
      row.status === "approved" && el("a", { href: pageOf(row.id), textContent: t("Ver su página") })));
}

function proposal(row) {
  const actions = el("div", { className: "row" });
  const review = (label, accept) =>
    actions.append(el("button", {
      textContent: label,
      onclick: async (event) => {
        let reason = "";
        if (!accept) {
          // cancelling the question cancels the rejection
          reason = prompt("Motivo del rechazo (lo verá quien lo propuso):", "");
          if (reason === null) return;
        }
        event.target.disabled = true;
        const result = await api("/api/review", { id: row.id, accept, reason, seen: row.updated_at });
        if (!result) {
          // it may have changed or been reviewed already: show how it is now
          const why = $("#notice").textContent;
          await refresh();
          return notice(why);
        }
        await refresh();
        notice(result.issueClosed ? "Hecho." : "Hecho, pero no se pudo cerrar el issue.");
      },
    }));
  review("Aceptar", true);
  review("Rechazar", false);
  actions.append(editButton(row));
  const links = [row.github_repo && parseRepo(row.github_repo).web, row.cia_url, row.dsx_url,
    row.icon_url, ...(row.screenshots || [])].filter(Boolean);
  return describe(row,
    row.target_item && el("p", { textContent: "Es un cambio a algo ya publicado." }),
    el("p", { textContent: row.description }),
    ...links.map((href) => el("div", {}, el("a", { href, textContent: href, rel: "noopener noreferrer", target: "_blank" }))),
    issueLink(row),
    actions);
}

function published(row) {
  const actions = el("div", { className: "row" });
  const action = (label, handler) => actions.append(el("button", { textContent: label, onclick: handler }));
  const update = async (changes) => {
    if (await run(state.db.from("items").update(changes).eq("id", row.id))) await refresh();
  };
  // entries left pending by the previous version of the web
  if (row.status !== "approved") action("Publicar", () => update({ status: "approved" }));
  else action("Ocultar", () => update({ status: "rejected" }));
  action(row.official ? "Quitar de Iker's" : "Poner en Iker's", () => update({ official: !row.official }));
  action("Editar", () => edit(row));
  if (row.status === "approved") action("Destacar", () => update({ featured_at: new Date().toISOString() }));
  action("Borrar", async () => {
    if (!confirm(`¿Borrar ${row.name}?`)) return;
    if (await run(state.db.from("items").delete().eq("id", row.id))) await refresh();
  });
  return describe(row, actions);
}

function showPending(count) {
  $("#admin-tab").textContent = count ? `Admin (${count})` : "Admin";
  const banner = $("#pending-banner");
  banner.textContent = count === 1 ? "Hay 1 propuesta por revisar" : `Hay ${count} propuestas por revisar`;
  banner.hidden = !count;
}
$("#pending-banner").addEventListener("click", () => hooks.go("/admin"));

async function refresh() {
  await hooks.reload();
  if (!state.db || !state.user) return;
  const rows = await run(state.db.from("submissions").select("*").order("created_at", { ascending: false }).limit(500));
  if (!rows) return;
  $("#mine").replaceChildren(...rows.filter((r) => r.user_id === state.user.id).map((r) => describe(r,
    r.target_item && el("div", { className: "meta", textContent: t("Cambio a algo publicado") }),
    r.reject_reason && el("div", { className: "reason", textContent: t("Motivo: {0}", r.reject_reason) }),
    issueLink(r),
    r.status !== "approved" && el("div", { className: "row" }, editButton(r)))));
  const mine = state.isAdmin ? [] : await run(state.db.from("items").select("*").eq("owner", state.user.id).limit(100));
  $("#owned-title").hidden = !mine?.length;
  $("#owned").replaceChildren(...(mine || []).map(owned));
  if (!state.isAdmin) return;
  const pending = rows.filter((r) => r.status === "pending");
  showPending(pending.length);
  $("#pending").replaceChildren(...(pending.length ? pending.map(proposal) : [el("li", { textContent: "Nada pendiente." })]));
  const items = await run(state.db.from("items").select("*").order("created_at", { ascending: false }).limit(500));
  if (items) $("#all").replaceChildren(...items.map(published));
  await showReports(items || []);
}

async function showReports(items) {
  // the table is not there until schema.sql has been run again
  const { data } = await state.db.from("reports").select("*").order("created_at", { ascending: false }).limit(100);
  const names = new Map(items.map((item) => [item.id, item.name]));
  $("#reports-title").hidden = !data?.length;
  $("#reports").replaceChildren(...(data || []).map((r) => el("li", {},
    el("strong", { textContent: names.get(r.item_id) || "Publicación borrada" }),
    el("p", { textContent: r.reason }),
    el("div", { className: "meta", textContent: day(r.created_at) }),
    r.issue_number && el("a", { href: `${REPOSITORY}/issues/${r.issue_number}`, textContent: `Issue #${r.issue_number}`, rel: "noopener" }),
    el("div", { className: "row" }, el("button", { textContent: "Resuelto", onclick: async () => {
      if (await run(state.db.from("reports").delete().eq("id", r.id))) await refresh();
    } })))));
}

// Admins add many at once from a .json file.
const picker = el("input", { type: "file", accept: ".json,application/json", hidden: true });
const importButton = el("button", { type: "button", textContent: "Importar .json", onclick: () => picker.click() });
const importResult = el("div", { className: "meta", role: "status" });
const importBox = el("div", { id: "import", hidden: true },
  el("p", { className: "hint", textContent: "Añade muchos juegos y apps de golpe desde un archivo. Los que ya están no se repiten." }),
  el("div", { className: "row" }, importButton), picker, importResult);
form.before(importBox);

picker.addEventListener("change", async () => {
  const file = picker.files[0];
  picker.value = ""; // the same file can be chosen again
  if (!file) return;
  importButton.disabled = true;
  importResult.replaceChildren("Leyendo...");
  try {
    await importFile(file);
  } catch (error) {
    importResult.replaceChildren(`No se pudo importar: ${error.message}`);
  }
  importButton.disabled = false;
});

async function importFile(file) {
  if (file.size > MAX_FILE) throw new Error("El archivo es demasiado grande.");
  const source = await file.text();
  const existing = await state.db.from("items").select("type,name,author,github_repo,cia_url,dsx_url").limit(2000);
  if (existing.error) throw new Error(existing.error.message);
  const { rows, repeated, problems } = plan(source, existing.data, Object.keys(CATEGORIES));
  const skipped = `${repeated} ya estaban, ${problems.length} con errores`;
  if (!rows.length || !confirm(`Se van a publicar ${rows.length} (${skipped}). ¿Seguir?`)) {
    importResult.replaceChildren(`Nada importado: ${rows.length} nuevos, ${skipped}.`, ...list(problems));
    return;
  }
  const { done, failed, plain } = await send(rows, async (group) => (await state.db.from("items").insert(group)).error,
    (sent, total) => importResult.replaceChildren(`Importando ${sent} de ${total}...`));
  await refresh();
  importResult.replaceChildren(
    `Importados ${done}. ${skipped}.`,
    plain ? el("p", { textContent: "Se han importado sin categoría: ejecuta supabase/schema.sql para tenerlas." }) : "",
    ...list([...problems, ...failed]));
}

const list = (lines) => (lines.length ? [el("ul", {}, ...lines.slice(0, 20).map((line) => el("li", { textContent: line })))] : []);

// the notice for admins also appears while the page stays open
setInterval(async () => {
  if (!state.isAdmin || document.hidden) return;
  const { count } = await state.db.from("submissions").select("id", { count: "exact", head: true }).eq("status", "pending");
  if (typeof count === "number") showPending(count);
}, 60000);

async function setUser(next) {
  state.user = next;
  state.isAdmin = state.user ? Boolean((await run(state.db.from("admins").select("user_id")))?.length) : false;
  $("#auth-form").hidden = Boolean(state.user);
  $("#signed").hidden = !state.user;
  $("#who").textContent = state.user ? `${state.user.email}${state.isAdmin ? " (admin)" : ""}` : "";
  $("#account-tab").textContent = t(state.user ? "Cuenta" : "Entrar");
  $("#admin-tab").hidden = !state.isAdmin;
  $("#submit-tab").textContent = t(state.isAdmin ? "Publicar" : "Proponer");
  $("#official-row").hidden = !state.isAdmin;
  importBox.hidden = !state.isAdmin;
  importResult.replaceChildren();
  $("#public-note").hidden = state.isAdmin;
  form.hidden = !state.user;
  $("#mine-title").hidden = !state.user || state.isAdmin;
  $("#mine").hidden = state.isAdmin;
  $("#login-first").hidden = Boolean(state.user);
  resetForm();
  if (!state.isAdmin) showPending(0);
  if (!state.user) {
    $("#mine").replaceChildren();
    $("#owned").replaceChildren();
    $("#owned-title").hidden = true;
    $("#pending").replaceChildren();
    $("#all").replaceChildren();
  }
  await refresh();
}

form.addEventListener("submit", async (event) => {
  event.preventDefault();
  // sent before the repository answered: wait for it
  if (!description.value.trim() && repoName()) {
    const info = await fillFromRepo();
    if (info && !description.value.trim()) {
      description.focus();
      return notice(t(ASK_DESCRIPTION));
    }
  }
  const data = new FormData(form);
  const row = Object.fromEntries(FIELDS.map((name) => [name, String(data.get(name) || "").trim()]));
  if (row.github_repo && !cleanRepo(row.github_repo))
    return notice(t("Pon un repositorio de GitHub (usuario/repo) o un enlace de GitLab, Codeberg o Gitea."));
  row.github_repo = cleanRepo(row.github_repo);
  if (!row.github_repo && !row.cia_url && !row.dsx_url) return notice(t("Pon un repositorio o un enlace de descarga."));
  row.screenshots = String(data.get("screenshots") || "").split(/\s+/).filter(Boolean);
  const images = [row.icon_url, ...row.screenshots].filter(Boolean);
  if (row.screenshots.length > 4) return notice(t("Como mucho 4 capturas."));
  if (images.some((url) => !PICTURE_URL.test(url)))
    return notice(t("El icono y las capturas tienen que estar en GitHub, GitLab, Codeberg o Gitea."));
  const button = $("#send");
  button.disabled = true;
  let message = null;
  if (proposalEdit) {
    if (await api("/api/submit", { ...row, id: proposalEdit.id })) message = t("Propuesta actualizada.");
  } else if (state.isAdmin) {
    for (const name of ["github_repo", "cia_url", "dsx_url", "icon_url"]) row[name] ||= null;
    // left out when empty and new, so publishing works on a database not yet upgraded
    if (!row.icon_url && editing?.icon_url === undefined) delete row.icon_url;
    if (!row.screenshots.length && editing?.screenshots === undefined) delete row.screenshots;
    if (!row.category && editing?.category === undefined) delete row.category;
    row.official = data.get("official") === "on";
    if (!editing) row.status = "approved";
    const query = editing ? state.db.from("items").update(row).eq("id", editing.id) : state.db.from("items").insert(row);
    if (await run(query)) message = t("Guardado.");
  } else if (await api("/api/submit", { ...row, target_item: target?.id || "" })) {
    message = t("Enviado. Se publicará cuando un admin lo acepte.");
  }
  button.disabled = false;
  if (!message) return;
  resetForm();
  await refresh();
  notice(message);
});

$("#auth-form").addEventListener("submit", async (event) => {
  event.preventDefault();
  if (!state.db) return notice(t("Falta configurar Supabase en Netlify."));
  const data = new FormData(event.target);
  const credentials = { email: data.get("email"), password: data.get("password") };
  const creating = event.submitter?.value === "up";
  const { data: result, error } = creating
    ? await state.db.auth.signUp({ ...credentials, options: { emailRedirectTo: location.origin } })
    : await state.db.auth.signInWithPassword(credentials);
  if (error) return notice(t(error.message));
  event.target.reset();
  if (creating && !result.session) notice(t("Revisa tu email para confirmar la cuenta."));
});

$("#sign-out").addEventListener("click", () => state.db.auth.signOut());

form.elements.category.append(...Object.keys(CATEGORIES).map((value) =>
  el("option", { value, textContent: category(value) })));

export async function startAccounts(given) {
  hooks = given;
  const settings = await (await fetch("/api/config.json")).json();
  if (!settings.url || !settings.anonKey) return;
  const { createClient } = await import("https://cdn.jsdelivr.net/npm/@supabase/supabase-js@2/+esm");
  state.db = createClient(settings.url, settings.anonKey);
  state.db.auth.onAuthStateChange((_event, session) => {
    const next = session?.user ?? null;
    // Supabase calls must not run inside this callback
    if (next?.id !== state.user?.id) setTimeout(() => setUser(next).then(() => hooks.signedIn()), 0);
  });
}
