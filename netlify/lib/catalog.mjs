// Turns database rows into the catalog the 3DS reads, taking version and
// downloads from each project's latest release (GitHub, GitLab, Codeberg, Gitea).
import { PICTURE_URL, normalizeRelease, parseRepo, releaseApi } from "../../web/forges.js";
import { addSizes, headersFor, repoMedia } from "./project.mjs";
import { isQr } from "../../web/media.js";

// with a token GitHub allows enough questions to notice a release in a minute or two
const CACHE_MS = 90 * 1000;
const CACHE_ANONYMOUS_MS = 10 * 60 * 1000;
const MEDIA_MS = 30 * 60 * 1000;
// with hundreds of entries a new server cannot ask for everything in one go: what
// does not fit is asked for in the next requests
const BUDGET_MS = 6000;
const releases = new Map(); // repo -> { at, value }
const media = new Map();

// Netlify resizes the picture, so the console never downloads a big one.
export function thumbnail(origin, url, width, height, fit) {
  if (!PICTURE_URL.test(url || "")) return "";
  const query = new URLSearchParams({ url, w: String(width), h: String(height), fit, fm: "png" });
  return `${origin}/.netlify/images?${query}`;
}

// Release notes as plain text the console can show.
export function plainNotes(body, limit = 1500) {
  const text = String(body || "")
    .replace(/\r/g, "")
    .replace(/<!--[\s\S]*?-->/g, "")
    .replace(/!\[[^\]]*\]\([^)]*\)/g, "")
    .replace(/\[([^\]]*)\]\([^)]*\)/g, "$1")
    .replace(/<[^>]+>/g, "")
    .replace(/^#{1,6}\s*/gm, "")
    .replace(/[*_`]{1,3}/g, "")
    .replace(/\n{3,}/g, "\n\n")
    .trim();
  return text.length > limit ? `${text.slice(0, limit)}...` : text;
}

const PICTURE = /\.(png|jpe?g)$/i;
const assetUrls = (release, prefix) =>
  (release?.assets || [])
    .filter((a) => a.name?.toLowerCase().startsWith(prefix) && PICTURE.test(a.name))
    .sort((a, b) => a.name.localeCompare(b.name, "en", { numeric: true }))
    .map((a) => a.browser_download_url);

const https = (url) =>
  typeof url === "string" && url.startsWith("https://") && url.length < 768;

const late = (deadline) => deadline !== undefined && Date.now() >= deadline;

export async function latestRelease(repo, { fetch, token, deadline, now = Date.now() }) {
  const cached = releases.get(repo);
  const keep = token || parseRepo(repo).kind !== "github" ? CACHE_MS : CACHE_ANONYMOUS_MS;
  if (cached && now - cached.at < keep) return cached.value;
  if (late(deadline)) return cached ? cached.value : null;
  try {
    const headers = headersFor(repo, token);
    // "has it changed?" costs GitHub's allowance nothing when the answer is no
    if (cached?.etag) headers["If-None-Match"] = cached.etag;
    const response = await fetch(releaseApi(repo), { headers, signal: AbortSignal.timeout(5000) });
    if (response.status === 304 && cached) {
      cached.at = now;
      return cached.value;
    }
    let value = null; // 404: the repository has no release yet
    if (response.ok) value = await addSizes(repo, normalizeRelease(repo, await response.json()), { fetch });
    else if (response.status !== 404) throw new Error(`${parseRepo(repo).name} ${response.status}`);
    releases.set(repo, { at: now, value, etag: response.headers?.get("etag") || "" });
    return value;
  } catch {
    return cached ? cached.value : null;
  }
}

export async function cachedMedia(repo, options, now = Date.now()) {
  const cached = media.get(repo);
  if (cached && now - cached.at < MEDIA_MS) return cached.value;
  if (late(options.deadline)) return cached ? cached.value : null;
  try {
    const value = await repoMedia(repo, options);
    media.set(repo, { at: now, value });
    return value;
  } catch {
    return cached ? cached.value : null;
  }
}

export const slugify = (name) =>
  String(name || "").normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase()
    .replace(/[^a-z0-9]+/g, "-").replace(/^-+|-+$/g, "").slice(0, 60) || "sin-nombre";

// One address per entry. Of two with the same name, the older one keeps it.
export function giveSlugs(rows, items) {
  const order = rows.map((row, i) => i)
    .sort((a, b) => String(rows[a].created_at || "").localeCompare(String(rows[b].created_at || "")) ||
      String(rows[a].id).localeCompare(String(rows[b].id)));
  const taken = new Set();
  for (const i of order) {
    let slug = slugify(rows[i].name);
    if (taken.has(slug)) slug = `${slug}-${String(rows[i].id).slice(0, 4)}`;
    while (taken.has(slug)) slug += "-2";
    taken.add(slug);
    items[i].slug = slug;
  }
  return items;
}

export function toItem(row, release, origin = "", found = null) {
  const downloads = [];
  for (const [format, fallback] of [["cia", row.cia_url], ["3dsx", row.dsx_url]]) {
    const asset = release?.assets?.find((a) => a.name?.toLowerCase().endsWith(`.${format}`));
    if (asset && https(asset.browser_download_url)) {
      downloads.push({ format, url: asset.browser_download_url, size: asset.size || 0 });
    } else if (https(fallback)) {
      downloads.push({ format, url: fallback, size: 0 });
    }
  }
  // With a repository, only its releases say what the version is. Guessing when it
  // cannot be reached would show false "new update" pop-ups.
  const version = row.github_repo ? release?.tag_name || "" : row.version || "";
  // what was set on the web wins; otherwise pictures attached to the release
  // then whatever the repository has in its README and folders
  const usable = (url) => PICTURE_URL.test(url) && /\.(png|jpe?g)$/i.test(url.split("?")[0]);
  const icon = row.icon_url || assetUrls(release, "icon")[0] || (usable(found?.icon || "") ? found.icon : "");
  let shots = row.screenshots?.length ? row.screenshots : assetUrls(release, "screenshot");
  if (!shots.length) shots = (found?.screenshots || []).filter(usable);
  if (!row.screenshots?.length) shots = shots.filter((url) => !isQr(url));
  return {
    id: row.id,
    type: row.type,
    name: row.name,
    author: row.author,
    description: row.description || "",
    official: row.official === true,
    repo: row.github_repo || "",
    version: version.slice(0, 40),
    downloads,
    icon: thumbnail(origin, icon, 48, 48, "cover"),
    screenshots: shots.slice(0, 4).map((url) => thumbnail(origin, url, 400, 240, "contain")).filter(Boolean),
    // the originals, for the web page
    iconSource: icon || "",
    screenshotSources: shots.slice(0, 4),
    notes: plainNotes(release?.body),
    count: row.download_count || 0,
    updated: release?.published_at || row.created_at || "",
    category: row.category || "",
    likes: row.likes || 0,
    dislikes: row.dislikes || 0,
    featuredAt: row.featured_at || "",
  };
}

export async function buildCatalog(rows, options) {
  const items = new Array(rows.length);
  const found = new Array(rows.length).fill(null);
  const run = { ...options, deadline: Date.now() + (options.budget ?? BUDGET_MS) };
  const each = async (order, task) => {
    let next = 0;
    const worker = async () => {
      while (next < order.length) await task(order[next++]);
    };
    await Promise.all(Array.from({ length: 16 }, worker));
  };
  // the ones never asked about first, then the oldest answers
  const age = (map, i) => map.get(rows[i].github_repo)?.at || 0;
  const all = rows.map((row, i) => i);
  const latest = new Array(rows.length).fill(null);
  await each([...all].sort((a, b) => age(releases, a) - age(releases, b)), async (i) => {
    if (rows[i].github_repo) latest[i] = await latestRelease(rows[i].github_repo, run);
  });
  // pictures only after every version has had its chance
  const needsPictures = (i) => rows[i].github_repo && options.media !== false &&
    !((rows[i].icon_url || assetUrls(latest[i], "icon").length) &&
      (rows[i].screenshots?.length || assetUrls(latest[i], "screenshot").length));
  await each(all.filter(needsPictures).sort((a, b) => age(media, a) - age(media, b)), async (i) => {
    found[i] = await cachedMedia(rows[i].github_repo, run);
  });
  for (const i of all) items[i] = toItem(rows[i], latest[i], options.origin, found[i]);
  giveSlugs(rows, items);
  // one entry of the week: the last one an admin picked
  const picked = items.reduce((best, item) => (item.featuredAt > (best?.featuredAt || "") ? item : best), null);
  for (const item of items) {
    item.featured = item === picked;
    delete item.featuredAt;
  }
  return items.filter((item) => item.downloads.length);
}
