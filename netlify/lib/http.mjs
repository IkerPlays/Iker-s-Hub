export const json = (body, status = 200) =>
  new Response(JSON.stringify(body), {
    status,
    headers: { "Content-Type": "application/json; charset=utf-8", "Cache-Control": "no-store" },
  });

export const supabaseUrl = (env) => (env.SUPABASE_URL || "").trim().replace(/\/+$/, "");

export const repository = (env) => env.SUBMISSIONS_REPO || "IkerPlays/Iker-s-Hub";
