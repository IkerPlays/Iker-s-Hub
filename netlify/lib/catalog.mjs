// Turns database rows into the catalog the 3DS reads, taking version and
// downloads from each project's latest GitHub release.

const CACHE_MS = 10 * 60 * 1000;
const releases = new Map(); // repo -> { at, value }

const https = (url) =>
  typeof url === "string" && url.startsWith("https://") && url.length < 768;

export async function latestRelease(repo, { fetch, token, now = Date.now() }) {
  const cached = releases.get(repo);
  if (cached && now - cached.at < CACHE_MS) return cached.value;
  try {
    const headers = { "User-Agent": "IkersHub", Accept: "application/vnd.github+json" };
    if (token) headers.Authorization = `Bearer ${token}`;
    const response = await fetch(`https://api.github.com/repos/${repo}/releases/latest`, {
      headers,
      signal: AbortSignal.timeout(5000),
    });
    let value = null; // 404: the repository has no release yet
    if (response.ok) value = await response.json();
    else if (response.status !== 404) throw new Error(`GitHub ${response.status}`);
    releases.set(repo, { at: now, value });
    return value;
  } catch {
    return cached ? cached.value : null;
  }
}

export function toItem(row, release) {
  const downloads = [];
  for (const [format, fallback] of [["cia", row.cia_url], ["3dsx", row.dsx_url]]) {
    const asset = release?.assets?.find((a) => a.name?.toLowerCase().endsWith(`.${format}`));
    if (asset && https(asset.browser_download_url)) {
      downloads.push({ format, url: asset.browser_download_url, size: asset.size || 0 });
    } else if (https(fallback)) {
      downloads.push({ format, url: fallback, size: 0 });
    }
  }
  // With a repository, only GitHub says what the version is. Guessing when it
  // cannot be reached would show false "new update" pop-ups.
  const version = row.github_repo ? release?.tag_name || "" : row.version || "";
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
  };
}

export async function buildCatalog(rows, options) {
  const items = new Array(rows.length);
  let next = 0;
  const worker = async () => {
    while (next < rows.length) {
      const i = next++;
      const repo = rows[i].github_repo;
      items[i] = toItem(rows[i], repo ? await latestRelease(repo, options) : null);
    }
  };
  await Promise.all(Array.from({ length: 8 }, worker));
  return items.filter((item) => item.downloads.length);
}
