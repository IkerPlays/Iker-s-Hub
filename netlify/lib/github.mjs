// The few GitHub calls the proposals need.

export function github(token, repo, fetcher = fetch) {
  const call = (method, path, body) =>
    fetcher(`https://api.github.com/repos/${repo}${path}`, {
      method,
      headers: {
        "User-Agent": "IkersHub",
        Accept: "application/vnd.github+json",
        Authorization: `Bearer ${token}`,
        "Content-Type": "application/json",
      },
      body: body && JSON.stringify(body),
      signal: AbortSignal.timeout(5000),
    });

  return {
    async openIssue(issue) {
      // fails with 422 when the label already exists, which is fine
      for (const [name, color] of [["propuesta", "7c5cff"], ["aceptado", "1f9a66"], ["rechazado", "d2553a"]])
        await call("POST", "/labels", { name, color }).catch(() => {});
      const response = await call("POST", "/issues", issue);
      if (!response.ok) throw new Error(`GitHub ${response.status}`);
      return (await response.json()).number;
    },

    // an edited proposal: same issue, open again if it had been rejected
    async updateIssue(number, issue, { reopen = false } = {}) {
      const response = await call("PATCH", `/issues/${number}`, {
        title: issue.title,
        body: issue.body,
        ...(reopen && { state: "open", labels: issue.labels }),
      });
      if (!response.ok) throw new Error(`GitHub ${response.status}`);
      await call("POST", `/issues/${number}/comments`, {
        body: reopen ? "Corregida y enviada de nuevo. Revisa el texto de arriba." : "Editada. Revisa el texto de arriba.",
      });
    },

    comment: (number, body) => call("POST", `/issues/${number}/comments`, { body }),

    // the last thing a person (not a bot) wrote on the issue
    async lastComment(number) {
      const response = await call("GET", `/issues/${number}/comments?per_page=100`);
      if (!response.ok) return "";
      const written = (await response.json()).filter((c) => c.user?.type !== "Bot");
      return written.at(-1)?.body?.slice(0, 500) || "";
    },

    async closeIssue(number, accepted, reason = "") {
      const why = reason ? ` Motivo: ${reason.replaceAll("@", "@\u200b")}` : "";
      await call("POST", `/issues/${number}/comments`, {
        body: accepted ? "Aceptado. Ya está publicado." : `Rechazado.${why}`,
      });
      const response = await call("PATCH", `/issues/${number}`, {
        state: "closed",
        state_reason: accepted ? "completed" : "not_planned",
      });
      if (!response.ok) throw new Error(`GitHub ${response.status}`);
    },
  };
}
