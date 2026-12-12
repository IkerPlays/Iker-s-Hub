// Everything a repository says about a project, in one shape for every forge.
import { normalizeRelease, parseRepo, projectApi } from "../../web/forges.js";
import { chooseMedia, fileBase, funding, rawBase, readmePath } from "../../web/media.js";

const TEXT_LIMIT = 200_000;

// The GitHub token only ever goes to GitHub's API.
export function headersFor(repo, token) {
  const headers = { "User-Agent": "IkersHub", Accept: "application/json" };
  if (token && parseRepo(repo).kind === "github") headers.Authorization = `Bearer ${token}`;
  return headers;
}

async function getJson(url, repo, { fetch, token }) {
  const response = await fetch(url, { headers: headersFor(repo, token), signal: AbortSignal.timeout(6000) });
  if (response.status === 404 || response.status === 409) return null; // 409: empty repository
  if (!response.ok) throw new Error(`${parseRepo(repo).name} ${response.status}`);
  return response.json();
}

// raw files are public: asked without the token
async function getText(url, { fetch }) {
  try {
    const response = await fetch(url, { headers: { "User-Agent": "IkersHub" }, signal: AbortSignal.timeout(6000) });
    return response.ok ? (await response.text()).slice(0, TEXT_LIMIT) : "";
  } catch {
    return "";
  }
}

const sizes = new Map(); // url -> bytes; an uploaded file never changes

// GitLab does not say how big its files are: each one is asked. Only files of
// the forge itself, never an address somebody typed.
export async function addSizes(repo, release, { fetch }) {
  const { kind, host } = parseRepo(repo);
  if (kind !== "gitlab" || !release) return release;
  const unknown = (release.assets || [])
    .filter((a) => !a.size && /\.(cia|3dsx)$/i.test(a.name) && String(a.browser_download_url).startsWith(`https://${host}/`))
    .slice(0, 6);
  await Promise.all(unknown.map(async (asset) => {
    const url = asset.browser_download_url;
    if (!sizes.has(url)) {
      try {
        const response = await fetch(url, { method: "HEAD", headers: { "User-Agent": "IkersHub" }, signal: AbortSignal.timeout(4000) });
        const bytes = Number(response.headers.get("content-length"));
        // a page asking to sign in also has a length
        if (!response.ok || /text\/html/.test(response.headers.get("content-type") || "") || !(bytes > 0)) return;
        if (sizes.size > 2000) sizes.clear();
        sizes.set(url, bytes);
      } catch {
        return;
      }
    }
    asset.size = sizes.get(url);
  }));
  return release;
}

// Every file's path, and the branch the raw links have to use.
export async function fileList(repo, options, branch = "") {
  const { kind } = parseRepo(repo);
  const api = projectApi(repo);
  if (kind === "gitlab") {
    const list = await getJson(`${api}/repository/tree?recursive=true&per_page=100`, repo, options);
    return { paths: (list || []).filter((e) => e.type === "blob").map((e) => e.path), branch: branch || "HEAD" };
  }
  let ref = branch || "HEAD";
  if (kind === "gitea" && !branch) ref = (await getJson(api, repo, options))?.default_branch || "main";
  const flag = kind === "gitea" ? "recursive=true&per_page=1000" : "recursive=1";
  const tree = await getJson(`${api}/git/trees/${encodeURIComponent(ref)}?${flag}`, repo, options);
  return { paths: (tree?.tree || []).filter((e) => e.type === "blob").map((e) => e.path), branch: ref };
}

// The pictures of a repository, for entries that have none of their own.
export async function repoMedia(repo, options) {
  const { kind, host, path } = parseRepo(repo);
  const { paths, branch } = await fileList(repo, options);
  const base = rawBase(kind, host, path, branch);
  const readme = readmePath(paths);
  return chooseMedia(paths, base, readme ? await getText(base + readme, options) : "");
}

const person = (name, avatar, url) => ({ name: name || "", avatar: avatar || "", url: url || "" });

function about(repo, data) {
  const { kind, host, path, web } = parseRepo(repo);
  if (kind === "gitlab") {
    return {
      description: data.description || "", website: "", topics: data.topics || [],
      stars: data.star_count || 0, forks: data.forks_count || 0, license: data.license?.name || "",
      branch: data.default_branch || "HEAD", url: web, issues: `${web}/-/issues`,
      owner: person(data.namespace?.name, data.namespace?.avatar_url || data.avatar_url,
        data.namespace?.web_url || `https://${host}/${path.split("/")[0]}`),
    };
  }
  return {
    description: data.description || "", website: data.homepage || data.website || "", topics: data.topics || [],
    stars: data.stargazers_count ?? data.stars_count ?? 0, forks: data.forks_count || 0,
    license: data.license?.spdx_id && data.license.spdx_id !== "NOASSERTION" ? data.license.spdx_id
      : data.license?.name || data.licenses?.[0] || "",
    branch: data.default_branch || "HEAD", url: web, issues: `${web}/issues`,
    owner: person(data.owner?.login, data.owner?.avatar_url,
      data.owner?.html_url || `https://${host}/${data.owner?.login || ""}`),
  };
}

function release(raw, r) {
  return {
    tag: r.tag_name || "",
    name: r.name || raw.name || r.tag_name || "",
    date: r.published_at || r.created_at || "",
    url: String(raw.html_url || raw._links?.self || "").startsWith("https://") ? raw.html_url || raw._links.self : "",
    prerelease: r.prerelease === true,
    notes: String(r.body || "").slice(0, 8000),
    assets: (r.assets || [])
      .filter((a) => String(a.browser_download_url).startsWith("https://"))
      .map((a) => ({ name: a.name, url: a.browser_download_url, size: a.size || 0, downloads: a.download_count || 0 })),
  };
}

export async function projectDetails(repo, options) {
  const { kind, host, path } = parseRepo(repo);
  const api = projectApi(repo);
  const data = await getJson(kind === "gitlab" ? `${api}?license=true` : api, repo, options);
  if (!data) return null;
  const info = about(repo, data);
  // any of these can fail on its own without losing the rest
  const soft = (promise, fallback) => promise.catch(() => fallback);
  const [releases, files, languages, people] = await Promise.all([
    soft(getJson(`${api}/releases?${kind === "gitea" ? "limit" : "per_page"}=30`, repo, options), null),
    soft(fileList(repo, options, info.branch), { paths: [], branch: info.branch }),
    soft(getJson(`${api}/languages`, repo, options), null),
    kind === "github" ? soft(getJson(`${api}/contributors?per_page=12`, repo, options), null) : null,
  ]);
  const base = rawBase(kind, host, path, files.branch);
  const readme = readmePath(files.paths);
  const fundingPath = files.paths.find((p) => p.toLowerCase() === ".github/funding.yml");
  const [markdown, fundingText] = await Promise.all([
    readme ? getText(base + readme, options) : "",
    fundingPath ? getText(base + fundingPath, options) : "",
  ]);
  const published = await Promise.all((releases || [])
    .filter((r) => !r.draft && !r.upcoming_release)
    .map(async (raw, i) => {
      const normal = normalizeRelease(repo, raw);
      return release(raw, i < 5 ? await addSizes(repo, normal, options) : normal);
    }));
  return {
    ...info,
    releases: published,
    readme: markdown,
    rawBase: base,
    fileBase: fileBase(kind, host, path, files.branch),
    media: chooseMedia(files.paths, base, markdown),
    funding: funding(fundingText),
    languages: languages || {},
    contributors: (Array.isArray(people) ? people : [])
      .filter((c) => c.type !== "Bot")
      .map((c) => person(c.login, c.avatar_url, c.html_url)),
  };
}

// Newest first, as the console shows them. The version is written as the catalog
// writes it, so both can be compared.
export async function listVersions(repo, options) {
  const { kind } = parseRepo(repo);
  const list = await getJson(`${projectApi(repo)}/releases?${kind === "gitea" ? "limit" : "per_page"}=30`, repo, options);
  const found = await Promise.all((list || [])
    .filter((raw) => !raw.draft && !raw.upcoming_release)
    .map(async (raw, i) => {
      let release = normalizeRelease(repo, raw);
      if (i < 10) release = await addSizes(repo, release, options);
      const downloads = [];
      for (const format of ["cia", "3dsx"]) {
        const asset = release.assets?.find((a) => a.name?.toLowerCase().endsWith(`.${format}`));
        const url = asset?.browser_download_url;
        if (url?.startsWith("https://") && url.length < 768) downloads.push({ format, url, size: asset.size || 0 });
      }
      return {
        version: String(release.tag_name || "").slice(0, 40),
        date: String(release.published_at || "").slice(0, 10),
        downloads,
      };
    }));
  return found.filter((entry) => entry.version && entry.downloads.length);
}

// The profile of whoever owns the repository.
export async function ownerProfile(repo, options) {
  const { kind, host, path, name } = parseRepo(repo);
  const login = path.split("/")[0];
  const profile = { forge: name, login, name: "", avatar: "", bio: "", website: "", url: `https://${host}/${login}`,
    followers: null, repos: null };
  let data = null;
  if (kind === "gitlab") {
    const list = await getJson(`https://${host}/api/v4/users?username=${encodeURIComponent(login)}`, repo, options);
    data = list?.[0];
    if (!data) {
      // a group, not a person
      data = await getJson(`https://${host}/api/v4/groups/${encodeURIComponent(login)}?with_projects=false`, repo, options);
      if (!data) return profile;
    }
  } else {
    data = await getJson(kind === "gitea" ? `https://${host}/api/v1/users/${login}` : `https://api.github.com/users/${login}`,
      repo, options);
    if (!data) return profile;
  }
  const website = data.blog || data.website || data.website_url || "";
  return {
    ...profile,
    name: data.name || data.full_name || "",
    avatar: data.avatar_url || "",
    bio: data.bio || data.description || "",
    website: !website ? "" : /^https?:\/\//i.test(website) ? website.replace(/^http:/i, "https:") : `https://${website}`,
    followers: data.followers ?? data.followers_count ?? null,
    repos: data.public_repos ?? null,
  };
}
