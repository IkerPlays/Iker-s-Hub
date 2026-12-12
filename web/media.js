// Finds a project's pictures: in its README and in its folders.

const PICTURE = /\.(png|jpe?g|gif|webp)$/i;
const SKIP = /(^|\/)(node_modules|vendor|third[_-]?party|external|libs?|build|romfs\/gfx)\//i;
// a picture of a QR code says nothing about the game
const QR = /(^|[\/_\-. ])qr([\/_\-. ]|code|$)|qrcode|qrserver/i;
const BADGE = /shields\.io|badge|\/workflows\/|buymeacoffee|ko-fi\.com|opencollective|sponsor|visitor|hits\./i;
const SHOT_FOLDER = /(^|\/)(screenshots?|screens|capturas|gallery|previews?)\//i;
const SHOT_NAME = /(screenshot|screen[-_ ]?\d|captura|preview)/i;
const ICON_NAME = /^(app[-_]?icon|icon|logo)([-_.@ ].*)?\.(png|jpe?g)$/i;

export const encodePath = (path) => path.split("/").map(encodeURIComponent).join("/");

// Where the files of a repository can be downloaded from, ending in "/".
export function rawBase(kind, host, path, branch = "HEAD") {
  const ref = encodePath(branch);
  if (kind === "gitlab") return `https://${host}/${path}/-/raw/${ref}/`;
  if (kind === "gitea") return `https://${host}/${path}/raw/branch/${ref}/`;
  return `https://raw.githubusercontent.com/${path}/${ref}/`;
}

// The same for the pages that show those files.
export function fileBase(kind, host, path, branch = "HEAD") {
  const ref = encodePath(branch);
  if (kind === "gitlab") return `https://${host}/${path}/-/blob/${ref}/`;
  if (kind === "gitea") return `https://${host}/${path}/src/branch/${ref}/`;
  return `https://github.com/${path}/blob/${ref}/`;
}

export function absolute(url, base) {
  try {
    const full = new URL(url, base);
    // a link to the page that shows a picture is not the picture
    if (full.hostname === "github.com" && /\/blob\//.test(full.pathname))
      full.pathname = full.pathname.replace("/blob/", "/raw/");
    return full.protocol === "https:" ? full.href : "";
  } catch {
    return "";
  }
}

export function isQr(url) {
  try {
    const { hostname, pathname } = new URL(url);
    return QR.test(hostname) || QR.test(decodeURIComponent(pathname));
  } catch {
    return false;
  }
}

export function readmeImages(markdown, base) {
  const found = [];
  const pattern = /!\[[^\]]*\]\(\s*<?([^)\s>]+)|<img\b[^>]*?\bsrc\s*=\s*["']([^"']+)["'][^>]*/gi;
  for (const match of String(markdown || "").matchAll(pattern)) {
    const url = absolute(match[1] || match[2], base);
    const about = /\balt\s*=\s*["'][^"']*\bQR\b/i.test(match[0]) || /^!\[[^\]]*\bQR\b/i.test(match[0]);
    if (url && !about && !BADGE.test(url) && !isQr(url) && !found.includes(url)) found.push(url);
  }
  return found;
}

// paths are every file in the repository
export function chooseMedia(paths, base, markdown = "") {
  const files = paths.filter((path) => PICTURE.test(path) && !SKIP.test(path) && !QR.test(path));
  const depth = (path) => path.split("/").length;
  const url = (path) => base + encodePath(path);

  const rank = (path) => {
    const name = path.split("/").pop();
    return (/^logo/i.test(name) ? 10 : 0) + depth(path);
  };
  const icons = files.filter((path) => ICON_NAME.test(path.split("/").pop())).sort((a, b) => rank(a) - rank(b));

  const inFolders = files
    .filter((path) => SHOT_FOLDER.test(path) || SHOT_NAME.test(path.split("/").pop()))
    .sort((a, b) => a.localeCompare(b, "en", { numeric: true }))
    .map(url);
  const inReadme = readmeImages(markdown, base).filter((found) => !/(^|\/)(icon|logo)[^/]*$/i.test(found));
  const banner = files.filter((path) => /^banner[^/]*$/i.test(path.split("/").pop())).map(url);

  // the 3D banner of the HOME Menu, if the project keeps one
  const models = paths
    .filter((path) => !SKIP.test(path) && (/\.cgfx$/i.test(path) || /(^|\/)banner[^/]*\.(bnr|bin)$/i.test(path)))
    .sort((a, b) => Number(!/banner/i.test(a)) - Number(!/banner/i.test(b)) || depth(a) - depth(b));

  return {
    banner3d: models.length ? url(models[0]) : "",
    icon: icons.length ? url(icons[0]) : "",
    screenshots: [...new Set([...inFolders, ...inReadme, ...banner])].slice(0, 12),
  };
}

export const readmePath = (paths) =>
  ["readme.md", "readme.markdown", "readme", "readme.txt"]
    .map((name) => paths.find((path) => path.toLowerCase() === name))
    .find(Boolean) || "";

// .github/FUNDING.yml, only the simple shapes those files have
export function funding(yaml) {
  const sites = {
    github: (v) => `https://github.com/sponsors/${v}`,
    patreon: (v) => `https://www.patreon.com/${v}`,
    ko_fi: (v) => `https://ko-fi.com/${v}`,
    open_collective: (v) => `https://opencollective.com/${v}`,
    liberapay: (v) => `https://liberapay.com/${v}`,
    buy_me_a_coffee: (v) => `https://www.buymeacoffee.com/${v}`,
    custom: (v) => (/^https:\/\//.test(v) ? v : /^[\w-]+(\.[\w-]+)+(\/|$)/.test(v) ? `https://${v}` : ""),
  };
  const found = [];
  let key = "";
  for (const raw of String(yaml || "").split(/\r?\n/)) {
    const line = raw.replace(/(^|\s)#.*$/, "");
    const start = /^([a-z_]+)\s*:\s*(.*)$/.exec(line);
    const item = /^\s+-\s*(.+)$/.exec(line) || /^-\s*(.+)$/.exec(line);
    let values = [];
    if (start) {
      key = start[1];
      values = start[2].replace(/^\[|\]\s*$/g, "").split(",");
    } else if (item) {
      values = [item[1]];
    }
    if (!Object.hasOwn(sites, key)) continue;
    for (const value of values) {
      const clean = value.trim().replace(/^["']|["']$/g, "");
      if (!clean || (key !== "custom" && !/^[\w.-]+$/.test(clean))) continue;
      const url = sites[key](clean);
      if (url && !found.some((f) => f.url === url)) found.push({ platform: key, name: clean, url });
    }
  }
  return found;
}
