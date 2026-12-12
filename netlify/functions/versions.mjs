// Every release of one entry that has something to install, for the 3DS to choose.
import { json } from "../lib/http.mjs";
import { cached, itemRepo } from "../lib/item.mjs";
import { listVersions } from "../lib/project.mjs";

export default async (request) => {
  const { repo, error } = await itemRepo(request);
  if (error) return error;
  try {
    return cached({ versions: await listVersions(repo, { fetch, token: process.env.GITHUB_TOKEN }) }, 90);
  } catch (problem) {
    console.error("versions:", problem.message);
    return json({ error: "El repositorio no responde ahora mismo." }, 502);
  }
};

export const config = { path: "/api/versions" };
