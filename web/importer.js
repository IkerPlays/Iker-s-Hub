// Many entries at once, from a .json file. Admins only (the database enforces it).
import { PICTURE_URL, cleanRepo } from "./forges.js";

export const MAX_FILE = 4 * 1024 * 1024;
const MAX_ENTRIES = 1000;

const text = (value, max) => (typeof value === "string" ? value.trim().slice(0, max) : "");
const link = (value) => (typeof value === "string" && value.length <= 700 && /^https:\/\/\S+$/.test(value) ? value : null);
const picture = (value) => (typeof value === "string" && value.length <= 500 && PICTURE_URL.test(value) ? value : null);

// The row an entry of the file becomes, held to the same rules as the database.
// { row } or { problem }
export function toRow(entry, categories) {
  if (!entry || typeof entry !== "object") return { problem: "no es un objeto" };
  const name = text(entry.name, 60);
  const author = text(entry.author, 40);
  if (!name || !author) return { problem: "falta el nombre o el autor" };
  if (entry.type !== "game" && entry.type !== "app") return { problem: "type tiene que ser game o app" };
  const repo = cleanRepo(entry.github_repo);
  if (entry.github_repo && (!repo || repo.length > 140)) return { problem: "repositorio no válido" };
  const row = {
    type: entry.type,
    name,
    author,
    description: text(entry.description, 600),
    github_repo: repo || null,
    cia_url: link(entry.cia_url),
    dsx_url: link(entry.dsx_url),
    version: text(entry.version, 40),
    icon_url: picture(entry.icon_url),
    screenshots: (Array.isArray(entry.screenshots) ? entry.screenshots : []).filter(picture).slice(0, 4),
    category: categories.includes(entry.category) ? entry.category : "",
    official: false,
    status: "approved",
  };
  if (!row.github_repo && !row.cia_url && !row.dsx_url) return { problem: "no tiene repositorio ni descarga" };
  return { row };
}

// Two entries with any of these in common are the same one.
const marks = (row) => [
  row.github_repo && `repo:${row.github_repo.toLowerCase()}:${row.name.toLowerCase()}`,
  row.cia_url && `cia:${row.cia_url}`,
  row.dsx_url && `3dsx:${row.dsx_url}`,
  `name:${row.type}:${row.name.toLowerCase()}:${row.author.toLowerCase()}`,
].filter(Boolean);

// Reads the file (a list, or {"items": [...]}) and leaves out what is already there.
export function plan(source, existing, categories) {
  const data = JSON.parse(source);
  const entries = Array.isArray(data) ? data : data?.items;
  if (!Array.isArray(entries)) throw new Error('El archivo tiene que ser una lista, o {"items": [...]}.');
  if (entries.length > MAX_ENTRIES) throw new Error(`Como mucho ${MAX_ENTRIES} entradas por archivo.`);
  const taken = new Set(existing.flatMap(marks));
  const result = { rows: [], repeated: 0, problems: [] };
  entries.forEach((entry, i) => {
    const { row, problem } = toRow(entry, categories);
    if (problem) return result.problems.push(`${entry?.name || `Entrada ${i + 1}`}: ${problem}`);
    const own = marks(row);
    if (own.some((mark) => taken.has(mark))) return result.repeated++;
    own.forEach((mark) => taken.add(mark));
    result.rows.push(row);
  });
  return result;
}

const withoutCategory = (row) => Object.fromEntries(Object.entries(row).filter(([key]) => key !== "category"));

// Inserts in groups; when a group is refused, one by one, so a single bad entry
// does not lose the others. insert(rows) gives the error, or null.
export async function send(rows, insert, progress = () => {}) {
  let done = 0;
  const failed = [];
  let plain = false; // the database has no category column yet
  const attempt = async (group) => {
    const error = await insert(plain ? group.map(withoutCategory) : group);
    if (error && !plain && /category/.test(error.message) && /column/.test(error.message)) {
      plain = true;
      return attempt(group);
    }
    return error;
  };
  for (let at = 0; at < rows.length; at += 50) {
    const group = rows.slice(at, at + 50);
    if (!(await attempt(group))) done += group.length;
    else
      for (const row of group) {
        const error = await attempt([row]);
        if (error) failed.push(`${row.name}: ${error.message}`);
        else done++;
      }
    progress(Math.min(at + 50, rows.length), rows.length);
  }
  return { done, failed, plain };
}
