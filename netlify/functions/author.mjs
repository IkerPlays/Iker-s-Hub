// The forge profile behind a published entry, for its author's page.
import { json } from "../lib/http.mjs";
import { cached, itemRepo } from "../lib/item.mjs";
import { ownerProfile } from "../lib/project.mjs";

export default async (request) => {
  const { repo, error } = await itemRepo(request);
  if (error) return error;
  try {
    return cached(await ownerProfile(repo, { fetch, token: process.env.GITHUB_TOKEN }), 1800);
  } catch (problem) {
    console.error("author:", problem.message);
    return json({ error: "El repositorio no responde ahora mismo." }, 502);
  }
};

export const config = { path: "/api/author" };
