// Checks a proposal and writes the text of its GitHub issue.
import { PICTURE_URL, cleanRepo } from "../../web/forges.js";

export const CATEGORIES = ["action", "adventure", "platform", "puzzle", "racing", "rpg", "strategy", "sports",
  "emulator", "utility", "media", "other"];

const LIMITS = { name: 60, author: 40, description: 600, github_repo: 140, cia_url: 700, dsx_url: 700, version: 40 };

export function cleanSubmission(input) {
  const text = (name) => (typeof input?.[name] === "string" ? input[name].trim() : "");
  const row = { type: text("type") };
  for (const name of Object.keys(LIMITS)) {
    row[name] = text(name);
    if (row[name].length > LIMITS[name]) return { error: `El campo ${name} es demasiado largo.` };
  }
  if (!["game", "app"].includes(row.type)) return { error: "Tipo no válido." };
  if (!row.name || !row.author) return { error: "Faltan el nombre o el autor." };
  if (row.github_repo) {
    row.github_repo = cleanRepo(row.github_repo);
    if (!row.github_repo) return { error: "Pon un repositorio de GitHub (usuario/repo) o un enlace de GitLab, Codeberg o Gitea." };
  }
  for (const name of ["cia_url", "dsx_url"])
    if (row[name] && !/^https:\/\/\S+$/.test(row[name])) return { error: "Los enlaces tienen que empezar por https://" };
  if (!row.github_repo && !row.cia_url && !row.dsx_url) return { error: "Pon un repositorio o un enlace de descarga." };
  for (const name of ["github_repo", "cia_url", "dsx_url"]) row[name] ||= null;

  const icon = text("icon_url");
  const shots = (Array.isArray(input.screenshots) ? input.screenshots : [])
    .filter((value) => typeof value === "string" && value.trim())
    .map((value) => value.trim());
  if (shots.length > 4) return { error: "Como mucho 4 capturas." };
  if ([icon, ...shots].some((value) => value && (value.length > 500 || !PICTURE_URL.test(value))))
    return { error: "El icono y las capturas tienen que estar en GitHub, GitLab, Codeberg o Gitea." };
  row.icon_url = icon || null;
  row.screenshots = shots;

  const category = text("category");
  if (category && !CATEGORIES.includes(category)) return { error: "Categoría no válida." };
  row.category = category;

  const target = text("target_item");
  if (target && !/^[0-9a-f-]{36}$/i.test(target)) return { error: "Publicación no válida." };
  row.target_item = target || null;
  return { row };
}

// What a user wrote must not mention people or break out of the code block.
const safe = (value) => String(value ?? "").replaceAll("```", "'''").replaceAll("@", "@​");

export function issueFor(submission) {
  const kind = submission.type === "game" ? "Juego" : "App";
  const lines = [
    ["Nombre", submission.name],
    ["Autor", submission.author],
    ["Tipo", kind],
    ["Repositorio", submission.github_repo],
    ["CIA", submission.cia_url],
    ["3DSX", submission.dsx_url],
    ["Versión", submission.version],
    ["Categoría", submission.category],
    ["Icono", submission.icon_url],
    ["Capturas", submission.screenshots?.join(" ")],
    ["Descripción", submission.description],
  ].filter(([, value]) => value);
  return {
    title: `[${submission.target_item ? "Cambio" : "Propuesta"}] ${kind}: ${safe(submission.name)}`,
    body:
      // first line, before anything a user wrote: what the workflow will accept
      (submission.updated_at ? `Revisión: ${submission.updated_at}\n\n` : "") +
      (submission.target_item ? `Cambio a una publicación existente (${submission.target_item}).\n\n` : "") +
      "```\n" +
      lines.map(([label, value]) => `${label}: ${safe(value)}`).join("\n") +
      "\n```\n\n" +
      "Para publicarlo, pon la etiqueta **aceptado**. Para rechazarlo, **rechazado**. " +
      "También se puede revisar desde la web.\n",
    labels: ["propuesta"],
  };
}

// The revision an issue was showing, or "" for issues without one.
export const issueRevision = (body) => /^Revisión: ([0-9T:.+-]+)\r?\n/.exec(body || "")?.[1] || "";
