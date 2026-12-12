// The releases, README and repository data of one published entry.
import { json } from "../lib/http.mjs";
import { cached, itemRepo } from "../lib/item.mjs";
import { projectDetails } from "../lib/project.mjs";

export default async (request) => {
  const { repo, error } = await itemRepo(request);
  if (error) return error;
  try {
    const details = await projectDetails(repo, { fetch, token: process.env.GITHUB_TOKEN });
    return details ? cached(details, 90) : json({ error: "No se encuentra el repositorio." }, 404);
  } catch (problem) {
    console.error("project:", problem.message);
    return json({ error: "El repositorio no responde ahora mismo." }, 502);
  }
};

export const config = { path: "/api/project" };
