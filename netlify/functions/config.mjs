import { publicKey } from "../lib/keys.mjs";

// The public Supabase settings the web page needs. That key is meant to be
// public: the database rules in supabase/schema.sql are what protect the data.
export default async () =>
  new Response(
    JSON.stringify({
      url: process.env.SUPABASE_URL || "",
      anonKey: publicKey(process.env),
    }),
    { headers: { "Content-Type": "application/json", "Cache-Control": "no-store" } },
  );

export const config = { path: "/api/config.json" };
