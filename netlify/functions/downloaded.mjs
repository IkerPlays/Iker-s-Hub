// Counts a download. The visitor is stored only as a daily hash of the address.
import { createHash } from "node:crypto";
import { json, supabaseUrl } from "../lib/http.mjs";
import { keyHeaders, secretKey } from "../lib/keys.mjs";

export default async (request, context) => {
  if (request.method !== "POST") return json({ error: "Método no permitido." }, 405);
  const url = supabaseUrl(process.env);
  const secret = secretKey(process.env);
  const id = new URL(request.url).searchParams.get("id") || "";
  if (!url || !secret || !/^[0-9a-f-]{36}$/i.test(id)) return json({ error: "Petición no válida." }, 400);

  const day = new Date().toISOString().slice(0, 10);
  const visitor = createHash("sha256")
    .update(`${context?.ip || "unknown"}|${day}|${secret}`)
    .digest("hex")
    .slice(0, 40);
  const response = await fetch(`${url}/rest/v1/rpc/count_download`, {
    method: "POST",
    headers: { ...keyHeaders(secret), "Content-Type": "application/json" },
    body: JSON.stringify({ p_item: id, p_visitor: visitor }),
  });
  return json({ ok: response.ok }, response.ok ? 200 : 502);
};

export const config = { path: "/api/downloaded" };
