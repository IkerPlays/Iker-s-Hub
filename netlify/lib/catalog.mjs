// Turns database rows into the catalog the 3DS reads, taking version and
// downloads from each project's latest release (GitHub, GitLab, Codeberg, Gitea).
import { PICTURE_URL, normalizeRelease, parseRepo, releaseApi } from "../../web/forges.js";

const CACHE_MS = 10 * 60 * 1000;
const releases = new Map(); // repo -> { at, value }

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

export async function latestRelease(repo, { fetch, token, now = Date.now() }) {
  const cached = releases.get(repo);
  if (cached && now - cached.at < CACHE_MS) return cached.value;
  try {
    const headers = { "User-Agent": "IkersHub", Accept: "application/json" };
    // the token is GitHub's: it never goes anywhere else
    if (token && parseRepo(repo).kind === "github") headers.Authorization = `Bearer ${token}`;
    const response = await fetch(releaseApi(repo), {
      headers,
      signal: AbortSignal.timeout(5000),
    });
    let value = null; // 404: the repository has no release yet
    if (response.ok) value = normalizeRelease(repo, await response.json());
    else if (response.status !== 404) throw new Error(`${parseRepo(repo).name} ${response.status}`);
    releases.set(repo, { at: now, value });
    return value;
  } catch {
    return cached ? cached.value : null;
  }
}

export function toItem(row, release, origin = "") {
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
  const icon = row.icon_url || assetUrls(release, "icon")[0];
  const shots = row.screenshots?.length ? row.screenshots : assetUrls(release, "screenshot");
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
  };
}

export async function buildCatalog(rows, options) {
  const items = new Array(rows.length);
  let next = 0;
  const worker = async () => {
    while (next < rows.length) {
      const i = next++;
      const repo = rows[i].github_repo;
      items[i] = toItem(rows[i], repo ? await latestRelease(repo, options) : null, options.origin);
    }
  };
  await Promise.all(Array.from({ length: 8 }, worker));
  return items.filter((item) => item.downloads.length);
}
