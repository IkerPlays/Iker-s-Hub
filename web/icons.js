// The drawings of the site, as SVG. Outlines that take the colour of the text.
const PATHS = {
  like: "M7 10v11H4V10zM7 10l4-7c1.5 0 2.7 1 2.4 2.8L13 9h5.5a2 2 0 0 1 2 2.4l-1.4 7.6a2.4 2.4 0 0 1-2.4 2H7",
  dislike: "M17 14V3h3v11zM17 14l-4 7c-1.5 0-2.7-1-2.4-2.8L11 15H5.5a2 2 0 0 1-2-2.4L4.9 5a2.4 2.4 0 0 1 2.4-2H17",
  download: "M12 3v12m-5-5 5 5 5-5M4 20h16",
  star: "m12 3 2.8 5.7 6.2.9-4.5 4.4 1 6.2-5.5-2.9-5.5 2.9 1-6.2L3 9.600l6.200-.900z",
  flag: "M5 21V4m0 0h11l-2 4 2 4H5",
  heart: "M12 20s-8-4.9-8-11a4.5 4.5 0 0 1 8-2.8A4.5 4.5 0 0 1 20 9c0 6.100-8 11-8 11z",
  fork: "M6 9v1a3 3 0 0 0 3 3h6a3 3 0 0 0 3-3V9M12 13v2M6 3a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM18 3a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM12 15a3 3 0 1 0 0 6 3 3 0 0 0 0-6z",
  scale: "M12 3v18M7 21h10M4 7h16M7 7l-3.500 7a3.500 3.500 0 0 0 7 0zM17 7l-3.500 7a3.500 3.500 0 0 0 7 0z",
  qr: "M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h2v2h-2zM18 18h2v2h-2zM18 14h2M14 20v-2",
  share: "M6 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM18 3a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM18 15a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM8.600 10.600l6.800-3.200M8.600 13.400l6.800 3.200",
  external: "M14 4h6v6M20 4l-9 9M19 14v6H4V5h6",
  down: "m6 9 6 6 6-6",
  left: "m15 5-7 7 7 7",
  right: "m9 5 7 7-7 7",
  globe: "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM3 12h18M12 3c2.500 2.500 3.800 5.500 3.800 9S14.500 18.500 12 21c-2.500-2.500-3.800-5.500-3.800-9S9.500 5.500 12 3z",
  search: "M10.500 4a6.500 6.500 0 1 0 0 13 6.500 6.500 0 0 0 0-13zM15.500 15.500 21 21",
  user: "M12 4a4 4 0 1 0 0 8 4 4 0 0 0 0-8zM4 21c0-4 3.600-6 8-6s8 2 8 6",
  code: "m8 7-5 5 5 5M16 7l5 5-5 5M14 4l-4 16",
  cube: "m12 3 8 4.500v9L12 21l-8-4.500v-9zM4 7.500l8 4.500 8-4.500M12 12v9",
  fire: "M12 3c1 4 6 5.500 6 11a6 6 0 0 1-12 0c0-2.500 1.300-4 2.500-5 0 2 1 3 2 3 0-3-.500-6 1.500-9z",
  sparkle: "M12 3l2 6 6 2-6 2-2 6-2-6-6-2 6-2zM19 15v6M16 18h6",
  game: "M7 7h10a5 5 0 0 1 4.800 6.400l-1 3.500a2.500 2.500 0 0 1-4.400.800L14.500 15h-5l-1.900 2.700a2.500 2.500 0 0 1-4.400-.800l-1-3.500A5 5 0 0 1 7 7zM7 10v4M5 12h4M16 11h.010M18 13h.010",
  app: "M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM16.500 13v7M13 16.500h7",
};

export function svg(name, className = "") {
  const ns = "http://www.w3.org/2000/svg";
  const node = document.createElementNS(ns, "svg");
  node.setAttribute("viewBox", "0 0 24 24");
  node.setAttribute("aria-hidden", "true");
  node.setAttribute("class", `svg ${className}`.trim());
  const path = document.createElementNS(ns, "path");
  path.setAttribute("d", PATHS[name] || PATHS.cube);
  node.append(path);
  return node;
}

export const CATEGORY_ICONS = {
  action: "fire", adventure: "globe", platform: "game", puzzle: "app", racing: "flag", rpg: "star",
  strategy: "scale", sports: "heart", emulator: "cube", utility: "code", media: "sparkle", other: "search",
};
