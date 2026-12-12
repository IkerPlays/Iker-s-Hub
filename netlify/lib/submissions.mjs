// Checks a proposal and writes the text of its GitHub issue.

const LIMITS = { name: 60, author: 40, description: 600, github_repo: 140, cia_url: 700, dsx_url: 700, version: 40 };

export function cleanSubmission(input) {
  const text = (name) => (typeof input?.[name] === "string" ? input[name].trim() : "");
  const row = { type: text("type") };
  for (const name of Object.keys(LIMITS)) {
    row[name] = text(name);
    if (row[name].length > LIMITS[name]) return { error: `El campo ${name} es demasiado largo.` };
  }
  row.github_repo = row.github_repo.replace(/^https:\/\/github\.com\//i, "").replace(/(\.git)?\/*$/, "");
  if (!["game", "app"].includes(row.type)) return { error: "Tipo no válido." };
  if (!row.name || !row.author) return { error: "Faltan el nombre o el autor." };
  if (row.github_repo && !/^[A-Za-z0-9_.-]+\/[A-Za-z0-9_.-]+$/.test(row.github_repo))
    return { error: "El repositorio tiene que ser usuario/repo." };
  for (const name of ["cia_url", "dsx_url"])
    if (row[name] && !/^https:\/\/\S+$/.test(row[name])) return { error: "Los enlaces tienen que empezar por https://" };
  if (!row.github_repo && !row.cia_url && !row.dsx_url) return { error: "Pon un repositorio de GitHub o un enlace." };
  for (const name of ["github_repo", "cia_url", "dsx_url"]) row[name] ||= null;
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
    ["Descripción", submission.description],
  ].filter(([, value]) => value);
  return {
    title: `[Propuesta] ${kind}: ${safe(submission.name)}`,
    body:
      "```\n" +
      lines.map(([label, value]) => `${label}: ${safe(value)}`).join("\n") +
      "\n```\n\n" +
      "Para publicarlo, pon la etiqueta **aceptado**. Para rechazarlo, **rechazado**. " +
      "También se puede revisar desde la web.\n",
    labels: ["propuesta"],
  };
}
