// The web page receives this key, so only a public one is ever accepted: a
// publishable key, or the legacy anon key. A secret key skips every database
// rule, and publishing it would hand the whole database to anyone.
export function publicKey(env) {
  const key = (env.SUPABASE_PUBLISHABLE_KEY || env.SUPABASE_ANON_KEY || "").trim();
  if (key.startsWith("sb_publishable_")) return key;
  try {
    const payload = JSON.parse(Buffer.from(key.split(".")[1], "base64url").toString());
    if (payload.role === "anon") return key;
  } catch {
    // not a legacy JWT key
  }
  return "";
}

// Server only: it skips the database rules and must never reach a browser.
export function secretKey(env) {
  return (env.SUPABASE_SECRET_KEY || "").trim();
}

export function keyHeaders(key) {
  // the old JWT keys also have to be sent as the bearer token
  return key.startsWith("eyJ") ? { apikey: key, Authorization: `Bearer ${key}` } : { apikey: key };
}
