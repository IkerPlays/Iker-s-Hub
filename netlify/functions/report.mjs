// "This download is broken": saved for the admins and opened as an issue.
import { github } from "../lib/github.mjs";
import { json, repository, supabaseUrl } from "../lib/http.mjs";
import { keyHeaders, publicKey, secretKey } from "../lib/keys.mjs";

const PER_DAY = 5;
// what a user wrote must not mention people or break out of the code block
const safe = (text) => String(text).replaceAll("```", "'''").replaceAll("@", "@​");

export default async (request) => {
  if (request.method !== "POST") return json({ error: "Método no permitido." }, 405);
  const env = process.env;
  const url = supabaseUrl(env);
  const secret = secretKey(env);
  if (!url || !secret || !publicKey(env)) return json({ error: "Falta configurar Supabase en Netlify." }, 500);

  const authorization = request.headers.get("authorization") || "";
  const who = await fetch(`${url}/auth/v1/user`, { headers: { apikey: publicKey(env), Authorization: authorization } });
  const user = who.ok ? await who.json() : null;
  if (!user?.id) return json({ error: "Entra con tu cuenta para avisar." }, 401);

  const input = await request.json().catch(() => null);
  const id = String(input?.id || "");
  const reason = String(input?.reason || "").trim();
  if (!/^[0-9a-f-]{36}$/i.test(id)) return json({ error: "Petición no válida." }, 400);
  if (reason.length < 3 || reason.length > 600) return json({ error: "Cuenta qué pasa (de 3 a 600 letras)." }, 400);

  const rest = async (path, options = {}) => {
    const response = await fetch(`${url}/rest/v1/${path}`, {
      ...options,
      headers: { ...keyHeaders(secret), "Content-Type": "application/json", Prefer: "return=representation" },
    });
    return { ok: response.ok, status: response.status, body: await response.json().catch(() => null) };
  };
  const found = await rest(`items?id=eq.${id}&status=eq.approved&select=id,name`);
  if (!found.ok || !found.body.length) return json({ error: "Eso ya no está en el catálogo." }, 404);

  const since = new Date(Date.now() - 24 * 3600 * 1000).toISOString();
  const recent = await rest(`reports?user_id=eq.${encodeURIComponent(user.id)}&created_at=gt.${since}&select=item_id`);
  if (!recent.ok) return json({ error: "La base de datos está sin actualizar: vuelve a ejecutar supabase/schema.sql." }, 503);
  if (recent.body.some((r) => r.item_id === id)) return json({ error: "Ya avisaste de este hoy. Gracias." }, 429);
  if (recent.body.length >= PER_DAY) return json({ error: "Has enviado demasiados avisos hoy." }, 429);

  const saved = await rest("reports", { method: "POST", body: JSON.stringify({ item_id: id, user_id: user.id, reason }) });
  if (!saved.ok) return json({ error: `Supabase ${saved.status}` }, 503);

  // without the issue the report is still in the admin page
  try {
    if (!env.GITHUB_TOKEN) throw new Error("GITHUB_TOKEN is not set");
    const number = await github(env.GITHUB_TOKEN, repository(env)).openIssue({
      title: `[Reporte] ${safe(found.body[0].name)}`,
      body: `Publicación: ${id}\n\n\`\`\`\n${safe(reason)}\n\`\`\`\n`,
      labels: ["reporte"],
    });
    await rest(`reports?id=eq.${saved.body[0].id}`, { method: "PATCH", body: JSON.stringify({ issue_number: number }) });
  } catch (problem) {
    console.error("could not open the report issue:", problem.message);
  }
  return json({ ok: true });
};

export const config = { path: "/api/report" };
