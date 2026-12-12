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

    async closeIssue(number, accepted) {
      await call("POST", `/issues/${number}/comments`, {
        body: accepted ? "Aceptado. Ya está publicado." : "Rechazado.",
      });
      const response = await call("PATCH", `/issues/${number}`, {
        state: "closed",
        state_reason: accepted ? "completed" : "not_planned",
      });
      if (!response.ok) throw new Error(`GitHub ${response.status}`);
    },
  };
}
