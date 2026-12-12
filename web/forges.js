// Where a project can live. Shared by the web page and the server.
// A repository is stored as "user/repo" (GitHub) or "host/path" (the rest).

const HOSTS = {
  "gitlab.com": { kind: "gitlab", name: "GitLab" },
  "codeberg.org": { kind: "gitea", name: "Codeberg" },
  "gitea.com": { kind: "gitea", name: "Gitea" },
};

export const PICTURE_URL =
  /^https:\/\/(github\.com|[a-z0-9-]+\.githubusercontent\.com|gitlab\.com|codeberg\.org|gitea\.com)\/\S+$/;

const SEGMENT = /^[A-Za-z0-9_.-]+$/;
const valid = (part) => SEGMENT.test(part) && part !== "." && part !== "..";

// Takes what a person pastes (a link, a clone address, "user/repo") and gives
// the form that is stored. "" if it is not a repository.
export function cleanRepo(text) {
  const parts = String(text || "")
    .trim()
    .replace(/^git@([^:/]+):/, "$1/")
    .replace(/^(https?:\/\/)?(www\.)?/i, "")
    .split(/[?#]/)[0]
    .split("/-/")[0] // GitLab's pages inside a project
    .replace(/\/+$/, "")
    .split("/");
  let host = parts[0].toLowerCase();
  if (host === "github.com" || Object.hasOwn(HOSTS, host)) parts.shift();
  else if (host.includes(".")) return "";
  else host = "github.com";
  // a link to the releases page still means the repository
  if (host !== "gitlab.com" && parts.length > 2) parts.length = 2;
  if (parts.length < 2) return "";
  parts[parts.length - 1] = parts.at(-1).replace(/\.git$/i, "");
  if (!parts.every(valid)) return "";
  return host === "github.com" ? parts.join("/") : `${host}/${parts.join("/")}`;
}

export function parseRepo(repo) {
  const parts = String(repo || "").split("/");
  const forge = Object.hasOwn(HOSTS, parts[0]) ? HOSTS[parts[0]] : null;
  const host = forge ? parts.shift() : "github.com";
  const path = parts.join("/");
  return { kind: forge?.kind || "github", name: forge?.name || "GitHub", host, path, web: `https://${host}/${path}` };
}

export function projectApi(repo) {
  const { kind, host, path } = parseRepo(repo);
  if (kind === "gitlab") return `https://${host}/api/v4/projects/${encodeURIComponent(path)}`;
  if (kind === "gitea") return `https://${host}/api/v1/repos/${path}`;
  return `https://api.github.com/repos/${path}`;
}

export function releaseApi(repo) {
  const latest = parseRepo(repo).kind === "gitlab" ? "releases/permalink/latest" : "releases/latest";
  return `${projectApi(repo)}/${latest}`;
}

const WANTED = /\.(cia|3dsx|png|jpe?g)$/i;

// The file a GitLab release link points to: its title can be anything.
function fileName(link, url) {
  if (WANTED.test(link.name || "")) return link.name;
  try {
    return decodeURIComponent(new URL(url).pathname.split("/").pop());
  } catch {
    return link.name || "";
  }
}

// A file dropped into the text of a GitLab release is stored as an "upload",
// written as a path inside the project.
const UPLOAD = /(\]\(\s*<?|^|\s)((?:https:\/\/[^\s()<>]+)?(?:\/-\/project\/\d+)?\/uploads\/[0-9a-f]{32}\/[^\s()<>]+)/gim;

function uploads(repo, text) {
  const { host, path } = parseRepo(repo);
  const files = [];
  const body = String(text || "").replace(UPLOAD, (match, before, target) => {
    let url = target;
    if (target.startsWith("/-/")) url = `https://${host}${target}`;
    else if (target.startsWith("/")) url = `https://${host}/${path}${target}`;
    else if (!target.startsWith(`https://${host}/`)) return match;
    let name = url.split("/").pop();
    try {
      name = decodeURIComponent(name);
    } catch {
      // a name with a stray %
    }
    if (WANTED.test(name)) files.push({ name, browser_download_url: url, size: 0 });
    return before + url;
  });
  return { body, files };
}

// Every forge's release in the shape GitHub uses. Gitea and Codeberg already do.
export function normalizeRelease(repo, release) {
  if (!release || parseRepo(repo).kind !== "gitlab") return release;
  const { body, files } = uploads(repo, release.description);
  const links = (release.assets?.links || []).map((link) => {
    const url = link.url || link.direct_asset_url || "";
    return { name: fileName(link, url), browser_download_url: url, size: 0 };
  });
  const listed = new Set(links.map((asset) => asset.browser_download_url));
  return {
    tag_name: release.tag_name || "",
    body,
    published_at: release.released_at || "",
    assets: [...links, ...files.filter((file) => !listed.has(file.browser_download_url) && listed.add(file.browser_download_url))],
  };
}

// What the form needs to know about a project.
export function projectInfo(repo, project) {
  const gitlab = parseRepo(repo).kind === "gitlab";
  return {
    name: String(project.name || "").replace(/[-_]+/g, " ").trim(),
    author: String((gitlab ? project.namespace?.name : project.owner?.login) || ""),
    description: String(project.description || "").trim(),
  };
}

// Asks the forge. null = no such project; version and files null = not known.
export async function lookupRepo(repo, fetcher = fetch, options = {}) {
  const found = await fetcher(projectApi(repo), options);
  if (!found.ok) return null;
  const info = { ...projectInfo(repo, await found.json()), version: "", files: null };
  const release = await fetcher(releaseApi(repo), options).catch(() => null);
  if (release?.ok) {
    const latest = normalizeRelease(repo, await release.json());
    info.version = latest.tag_name;
    info.files = (latest.assets || []).map((asset) => asset.name).filter((name) => /\.(cia|3dsx)$/i.test(name));
  } else if (release?.status === 404) {
    info.files = [];
  }
  return info;
}
