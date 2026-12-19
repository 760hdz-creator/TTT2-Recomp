// TTT2 Recomp Ranked: one page, routes in the address's hash, data from the game server's public API through
// /api (functions/api). ?api=<address> names another API (a server on this PC while developing).
(function () {
  "use strict";
  const API = new URLSearchParams(location.search).get("api") || "/api";
  const main = document.getElementById("main");
  const BOARDS = { ranked: "Ranked", lounge: "Lounge" };
  const SITE = "TTT2 Recomp Ranked";

  // ---- helpers
  const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
  const num = (n) => Number(n).toLocaleString("en-US");
  const many = (n, one, more) => `${num(n)} ${n === 1 ? one : more}`;
  const fighter = (id) => (window.FIGHTERS[id] !== undefined ? window.FIGHTERS[id] : "Fighter " + id);
  const stage = (id) => (id === null || id === undefined ? "" : window.STAGES[id] || "Stage " + id);
  const chips = (ids) => (ids || []).map((id) => `<span class="chip">${esc(fighter(id))}</span>`).join("");
  const playerLink = (id, name) => (id ? `<a class="name" href="#/player/${esc(id)}">${esc(name)}</a>` : `<span class="name">${esc(name)}</span>`);
  const pct = (part, whole) => (whole > 0 ? Math.min(100, part / whole * 100).toFixed(1) : "0");

  function ago(unix) {
    if (!unix) return "never";
    const s = Math.max(0, Date.now() / 1000 - unix);
    if (s < 90) return "just now";
    if (s < 3600) return Math.round(s / 60) + " min ago";
    if (s < 86400) return Math.round(s / 3600) + " h ago";
    if (s < 86400 * 60) return Math.round(s / 86400) + " d ago";
    return new Date(unix * 1000).toLocaleDateString(undefined, { year: "numeric", month: "short", day: "numeric" });
  }

  async function get(path) {
    const r = await fetch(API + path, { headers: { accept: "application/json" } });
    let v = null;
    try { v = await r.json(); } catch { /* not JSON: an error below */ }
    if (!r.ok || v === null) {
      const e = new Error((v && v.error) || "HTTP " + r.status);
      e.status = r.status;
      throw e;
    }
    return v;
  }

  let visit = 0; // a page that answers after the visitor moved on draws nothing
  function show(html) { main.innerHTML = html; }
  function title(t) { document.title = t ? t + " · " + SITE : SITE; }
  function loading() {
    main.setAttribute("aria-busy", "true");
    show(`<div class="skel" role="status"><span class="sr">Loading</span><i></i><i></i><i></i><i></i></div>`);
  }
  function fail(e) {
    if (e.status === 404) {
      show(`<div class="fail"><h1>Not found</h1><p class="lead">There is no such page or player.</p><a class="retry" href="#/">Back to the start</a></div>`);
      return;
    }
    show(`<div class="fail" role="alert"><h1>The game server does not answer</h1><p class="lead">${esc(e.message)}. The ratings are safe: try again in a moment.</p>
      <button class="retry" type="button" id="retry">Try again</button></div>`);
    document.getElementById("retry").addEventListener("click", route);
  }

  // ---- shared pieces
  const section = (heading, body, o = {}) => `<section class="panel ${o.theme ? "t-" + o.theme : ""}"${o.id ? ` id="${o.id}"` : ""}>
    <div class="head"><h2>${heading}</h2>${o.side || ""}</div><div class="body ${o.flush ? "flush" : ""}">${body}</div></section>`;
  const more = (href, text) => `<a href="${href}">${text} <span aria-hidden="true">→</span></a>`;
  const place = (n) => `<span class="place ${n >= 1 && n <= 3 ? "p" + n : ""}"><i>${n || "–"}</i></span>`;

  function ratingCell(p) {
    return `<span class="rating">${num(p.rating)}</span><span class="dev" title="How sure the rating is: smaller is surer">±${p.deviation}</span>`;
  }

  const NOBODY = `<p class="note">Nobody is ranked yet. A player is ranked after about ten rated matches.</p>`;
  function boardTable(players, short) {
    if (!players.length) return NOBODY;
    const rows = players.map((p) => `<tr>
      <td class="rankcell">${place(p.rank)}</td>
      <td>${playerLink(p.id, p.name)}</td>
      ${short ? "" : `<td class="hide-s">${chips(p.fighters)}</td>`}
      <td class="num">${ratingCell(p)}</td>
      <td class="num"><span class="win">${num(p.wins)}</span> – <span class="loss">${num(p.losses)}</span></td>
      ${short ? "" : `<td class="num">${p.winRate.toFixed(1)}%</td>
      <td class="num hide-s">${p.streak > 1 ? p.streak + " wins" : "–"}</td>
      <td class="num hide-s">${p.peak ? num(p.peak) : "–"}</td>
      <td class="num hide-s dim">${ago(p.last)}</td>`}
    </tr>`).join("");
    return `<div class="scroll"><table>
      <thead><tr><th><span class="sr">Place</span>#</th><th>Player</th>${short ? "" : `<th class="hide-s">Plays</th>`}<th class="num">Rating</th><th class="num">W – L</th>
      ${short ? "" : `<th class="num">Win rate</th><th class="num hide-s">Streak</th><th class="num hide-s">Peak</th><th class="num hide-s">Last match</th>`}</tr></thead>
      <tbody>${rows}</tbody></table></div>`;
  }

  // The first three of a board, as steps.
  function podium(players) {
    const names = ["Champion", "Second", "Third"];
    return `<ol class="podium">${players.map((p, i) => `<li class="step p${i + 1}">
      <span class="no">${names[i]}</span>
      <span class="who">${playerLink(p.id, p.name)}</span>
      <span class="rating">${num(p.rating)}<span class="dev">±${p.deviation}</span></span>
      <span class="sub"><span class="win">${num(p.wins)}</span> – <span class="loss">${num(p.losses)}</span> · ${p.winRate.toFixed(1)}%${p.fighters && p.fighters.length ? " · " + p.fighters.map((f) => esc(fighter(f))).join(" / ") : ""}</span>
    </li>`).join("")}</ol>`;
  }

  function matchItem(m) {
    const [a, b] = m.sides;
    if (!a || !b) return "";
    const side = (s, right) => {
      const delta = s.delta === null || s.delta === undefined ? "" :
        ` · <span class="${s.delta >= 0 ? "win" : "loss"}">${s.delta >= 0 ? "+" : ""}${s.delta}</span> ${num(s.rating)}`;
      return `<div class="side ${right ? "right" : ""} ${s.won ? "won" : ""}">
        <span class="who">${playerLink(s.id, s.name)}${s.won ? `<span class="sr"> (winner)</span>` : ""}</span>
        <span class="sub">${(s.fighters || []).map((f) => esc(fighter(f))).join(" / ") || "&nbsp;"}${delta}</span></div>`;
    };
    const score = a.rounds !== null && b.rounds !== null ? `${a.rounds} – ${b.rounds}` : a.won ? "WIN – LOSS" : "LOSS – WIN";
    const kind = m.board || "player";
    const label = { ranked: "Ranked", lounge: "Lounge", player: "Player match" }[kind];
    return `<li class="match">${side(a, false)}
      <div class="mid"><span class="score"><i>${score}</i></span>
        <span class="sub"><span class="tag ${kind}">${label}</span> ${ago(m.ended)}</span>
        ${m.stage === null || m.stage === undefined ? "" : `<span class="sub">${esc(stage(m.stage))}</span>`}</div>
      ${side(b, true)}</li>`;
  }

  // A feed of matches with "Show more": `path` is the API address without `before`.
  function feed(el, path, first) {
    const list = el.querySelector(".matches"), button = el.querySelector(".more");
    const add = (page) => {
      list.insertAdjacentHTML("beforeend", page.matches.map(matchItem).join(""));
      if (!list.children.length) list.outerHTML = `<p class="note">No matches with a result yet.</p>`;
      button.hidden = !page.next;
      button.dataset.next = page.next || "";
    };
    add(first);
    button.addEventListener("click", async () => {
      button.disabled = true;
      try { add(await get(path + (path.includes("?") ? "&" : "?") + "before=" + button.dataset.next)); button.textContent = "Show more"; }
      catch { button.textContent = "Could not load more. Try again."; }
      button.disabled = false;
    });
  }
  const feedShell = `<ul class="matches"></ul><button class="more" type="button" hidden>Show more</button>`;

  function tabs(route, current) {
    return `<div class="tabs t-${current}">${Object.keys(BOARDS).map((b) =>
      `<a href="#/${route}/${b}" aria-current="${b === current}"><span>${BOARDS[b]}</span></a>`).join("")}</div>`;
  }

  // ---- the lounge now (/v1/lounge)
  // The game's lobby list: five lobbies, each a lounge of `capacity` players. A server from before the lobbies names
  // none: its lounges are LOBBY 1's.
  function lobbiesOf(d) {
    const capacity = d.capacity || 32;
    const lobbies = d.lobbies && d.lobbies.length ? d.lobbies
      : [1, 2, 3, 4, 5].map((n) => ({ lobby: n, players: n === 1 ? d.players : 0, lounges: n === 1 ? d.lounges.length : 0 }));
    return { capacity, lobbies };
  }

  function lobbyTiles(d, link) {
    const { capacity, lobbies } = lobbiesOf(d);
    return `<ul class="lobbies">${lobbies.map((l) => {
      // a lobby is full when a lounge of it holds no more: its players are counted over all its lounges
      const room = Math.max(1, l.lounges) * capacity, full = l.players >= room;
      const state = full ? "Full" : l.players ? "Open" : "Empty";
      const inner = `<b>Lobby ${l.lobby}</b><span class="count">${num(l.players)}<small>/${capacity}</small></span>
        <span class="state">${state}${l.lounges > 1 ? ` · ${l.lounges} lounges` : ""}</span>
        <span class="fill" aria-hidden="true"><i style="width:${pct(l.players, room)}%"></i></span>`;
      const cls = `lobby ${full ? "full" : l.players ? "open" : ""}`;
      return `<li>${link ? `<a class="${cls}" href="#/lounge">${inner}</a>` : `<div class="${cls}">${inner}</div>`}</li>`;
    }).join("")}</ul>`;
  }

  function loungeRooms(d) {
    if (!d.lounges.length) return `<p class="note">Nobody is in a lounge right now. Pick a lobby in the game's FIGHTING LOUNGE to open one.</p>`;
    const seat = (who, playing) => (who ? playerLink(who.id, who.name) : `<span class="dim">${playing ? "Player" : "Open seat"}</span>`);
    return d.lounges.map((l) => {
      const cabinets = l.cabinets.map((c) => {
        const state = c.playing ? ["playing", "Playing"] : c.seats[0] && c.seats[1] ? ["ready", "Getting ready"] : ["waiting", "Waiting"];
        const facts = [c.stage >= 0 ? esc(stage(c.stage)) : "Random stage"];
        if (c.queue) facts.push(c.queue + " waiting");
        if (c.matches) facts.push(many(c.matches, "match", "matches"));
        const streak = c.champion && c.streak > 1 ? `<div class="sub streak">${esc(c.champion.name)}: ${c.streak} wins in a row</div>` : "";
        return `<li class="cab ${state[0]}"><div class="cabhead"><b>Cabinet ${String(c.number).padStart(2, "0")}</b><span class="tag">${state[1]}</span></div>
          <div class="versus">${seat(c.seats[0], c.playing)}<i>vs</i>${seat(c.seats[1], c.playing)}</div>
          <div class="sub">${facts.join(" · ")}</div>${streak}</li>`;
      }).join("");
      const others = l.members - l.players.length;
      return `<div class="room"><div class="roomhead"><b>Lobby ${l.lobby || 1}</b>
          <span class="dim">${many(l.members, "player", "players")} · open since ${ago(l.since)}</span></div>
        <div class="people">${l.players.map((p) => `<span class="chip">${playerLink(p.id, p.name)}</span>`).join("")}${others > 0 ? `<span class="chip dim">+${others}</span>` : ""}</div>
        ${cabinets ? `<ul class="cabs">${cabinets}</ul>` : `<p class="dim flat">Nobody sits at a cabinet.</p>`}</div>`;
    }).join("");
  }

  // Asks an element's data again every 5 s while it is on the page and the tab is seen.
  function live(id, path, draw) {
    const el = document.getElementById(id);
    if (!el) return;
    const timer = setInterval(async () => {
      if (!el.isConnected) { clearInterval(timer); return; }
      if (document.hidden) return;
      try {
        const d = await get(path);
        if (el.isConnected) draw(el, d);
      } catch { /* the next try may work */ }
    }, 5000);
  }

  // ---- pages
  const pages = {
    async home() {
      title("");
      const [home, ranked, lounge, recent, now] = await Promise.all([get("/v1/home"), get("/v1/leaderboard?board=ranked"),
        get("/v1/leaderboard?board=lounge"), get("/v1/matches"), get("/v1/lounge").catch(() => null)]);
      const r = home.boards.ranked, l = home.boards.lounge;
      return [`<h1>${esc(home.server)}</h1>
        <p class="lead">Ratings, player pages and match history for online play on the TTT2 Recomp official server: ranked matches and the Fighting Lounge's cabinets.</p>
        <div class="figures">
          <div class="figure live"><b>${num(home.online)}</b><span>players online</span></div>
          <div class="figure live"><b>${num(home.inMatches)}</b><span>in a match now</span></div>
          <div class="figure live"><b>${num(home.inLounge || 0)}</b><span>in the lounge now</span></div>
          <div class="figure"><b>${num(r.ranked)}</b><span>ranked players</span></div>
          <div class="figure"><b>${num(r.matches)}</b><span>ranked matches</span></div>
          <div class="figure"><b>${num(l.matches)}</b><span>cabinet matches</span></div>
        </div>
        ${now ? `<section class="panel t-lounge"><div class="head"><h2>Fighting Lounge lobbies</h2>${more("#/lounge", "The lounge now")}</div>
          <div id="lobbies">${lobbyTiles(now, true)}</div></section>` : ""}
        <div class="grid cols2">
          ${section("Ranked: top players", boardTable(ranked.players.slice(0, 8), true), { theme: "ranked", flush: true, side: more("#/leaderboard/ranked", "Full board") })}
          ${section("Lounge: top players", boardTable(lounge.players.slice(0, 8), true), { theme: "lounge", flush: true, side: more("#/leaderboard/lounge", "Full board") })}
        </div>
        ${section("Latest matches", recent.matches.length ? `<ul class="matches">${recent.matches.slice(0, 8).map(matchItem).join("")}</ul>`
          : `<p class="note">No matches with a result yet.</p>`, { flush: true, side: more("#/matches", "All matches") })}`,
      () => live("lobbies", "/v1/lounge", (el, d) => { el.innerHTML = lobbyTiles(d, true); })];
    },

    async leaderboard(board, pageText) {
      if (!BOARDS[board]) board = "ranked";
      const page = Math.max(1, parseInt(pageText, 10) || 1);
      title(BOARDS[board] + " leaderboard");
      const d = await get(`/v1/leaderboard?board=${board}&page=${page}`);
      const count = Math.max(1, Math.ceil(d.total / d.perPage));
      const pager = count < 2 ? "" : `<nav class="pager" aria-label="Pages">
        ${page > 1 ? `<a href="#/leaderboard/${board}/${page - 1}">← Previous</a>` : ""}
        <span>Page ${page} of ${count}</span>
        ${page < count ? `<a href="#/leaderboard/${board}/${page + 1}">Next →</a>` : ""}</nav>`;
      // the first page: the first three stand on the podium, the table goes on below them
      const top = page === 1 && d.players.length >= 3 ? d.players.slice(0, 3) : [];
      const rest = d.players.slice(top.length);
      return [`<h1>Leaderboard</h1>
        <p class="lead">${board === "ranked" ? "Ranked matches on the official server." : "Cabinet matches in the Fighting Lounge: winner stays."} ${many(d.total, "ranked player", "ranked players")}.</p>
        ${tabs("leaderboard", board)}
        ${top.length ? podium(top) : ""}
        <section class="panel t-${board}"><div class="body flush">${rest.length || !top.length ? boardTable(rest, false) : ""}${pager}</div></section>`];
    },

    async player(id) {
      const p = await get("/v1/player?id=" + encodeURIComponent(id));
      title(p.name);
      const first = await get("/v1/player/matches?id=" + encodeURIComponent(id));
      const card = (b) => {
        const r = p.ratings[b];
        if (!r) return section(BOARDS[b], `<p class="note">No rated ${b === "ranked" ? "ranked" : "cabinet"} matches yet.</p>`, { theme: b });
        const games = r.wins + r.losses;
        return section(BOARDS[b], `<div class="boardcard">
          <div class="top2"><div><div class="big">${num(r.rating)}<span class="dev">±${r.deviation}</span></div>
            <span class="dim">${r.rank ? "Rank #" + num(r.rank) : "Rating still settling"}</span></div>
            <div class="dim">Last match ${ago(r.last)}</div></div>
          <div class="split" role="img" aria-label="${r.wins} wins, ${r.losses} losses"><i class="w" style="width:${pct(r.wins, games)}%"></i><i class="l" style="width:${pct(r.losses, games)}%"></i></div>
          <div class="splitlabel"><span class="win">${many(r.wins, "win", "wins")}</span><span class="loss">${many(r.losses, "loss", "losses")}</span></div>
          <div class="kv">
            <div><b>${r.winRate.toFixed(1)}%</b><span>win rate</span></div>
            <div><b>${r.streak}</b><span>current streak</span></div>
            <div><b>${r.bestStreak}</b><span>best streak</span></div>
            <div><b>${r.peak ? num(r.peak) : "–"}</b><span>peak rating</span></div>
          </div></div>`, { theme: b, side: r.provisional ? `<span class="tag" title="Ranked after about ten rated matches, and again after a long break">Not ranked yet</span>` : "" });
      };
      const fighters = (b) => {
        const fs = p.fighters[b] || [];
        if (!fs.length) return "";
        const most = Math.max(...fs.map((f) => f.picks));
        return section(BOARDS[b] + ": fighters", `<div class="scroll"><table>
          <thead><tr><th>Fighter</th><th class="num">Matches</th><th class="barcell"><span class="sr">Share</span></th><th class="num">Win rate</th></tr></thead><tbody>
          ${fs.slice(0, 12).map((f) => `<tr><td class="name">${esc(fighter(f.fighter))}</td><td class="num">${num(f.picks)}</td>
            <td class="barcell"><div class="meter"><i style="width:${pct(f.picks, most)}%"></i></div></td>
            <td class="num">${f.winRate.toFixed(1)}%</td></tr>`).join("")}</tbody></table></div>`, { theme: b, flush: true });
      };
      return [`<h1>${esc(p.name)}</h1>
        <p class="lead">Playing here since ${p.firstSeen ? new Date(p.firstSeen * 1000).toLocaleDateString(undefined, { year: "numeric", month: "long", day: "numeric" }) : "an unknown day"} · last seen ${ago(p.lastSeen)}</p>
        <div class="grid cols2">${card("ranked")}${card("lounge")}</div>
        <div class="grid cols2">${fighters("ranked")}${fighters("lounge")}</div>
        ${section("Match history", feedShell, { id: "history", flush: true })}`,
      () => feed(document.getElementById("history"), "/v1/player/matches?id=" + encodeURIComponent(id), first)];
    },

    async matches() {
      title("Matches");
      const first = await get("/v1/matches");
      return [`<h1>Matches</h1><p class="lead">Every match on the official server whose result both players' games reported, newest first.</p>
        <section class="panel" id="all"><div class="body flush">${feedShell}</div></section>`,
      () => feed(document.getElementById("all"), "/v1/matches", first)];
    },

    async fighters(board) {
      if (!BOARDS[board]) board = "ranked";
      title("Fighters");
      const d = await get("/v1/fighters?board=" + board);
      const total = d.fighters.reduce((n, f) => n + f.picks, 0), most = Math.max(1, ...d.fighters.map((f) => f.picks));
      const rows = d.fighters.map((f, i) => `<tr><td class="rankcell">${place(i + 1)}</td><td class="name">${esc(fighter(f.fighter))}</td>
        <td class="num">${num(f.picks)}</td>
        <td class="barcell"><div class="meter"><i style="width:${pct(f.picks, most)}%"></i></div></td>
        <td class="num">${pct(f.picks, total)}%</td>
        <td class="num">${f.picks >= 20 ? f.winRate.toFixed(1) + "%" : `<span class="dim" title="Shown from 20 matches">–</span>`}</td></tr>`).join("");
      return [`<h1>Fighters</h1><p class="lead">How often each fighter is picked and how often their team wins, over every ${board === "ranked" ? "ranked" : "lounge cabinet"} match with a result. A win rate shows from 20 matches.</p>
        ${tabs("fighters", board)}
        <section class="panel t-${board}"><div class="body flush">${d.fighters.length ? `<div class="scroll"><table><thead><tr><th>#</th><th>Fighter</th><th class="num">Picked</th><th class="barcell"><span class="sr">Share</span></th>
          <th class="num">Pick rate</th><th class="num">Win rate</th></tr></thead><tbody>${rows}</tbody></table></div>` : `<p class="note">No matches with a result yet.</p>`}</div></section>`];
    },

    async lounge() {
      title("Fighting Lounge");
      const [board, rec, now] = await Promise.all([get("/v1/leaderboard?board=lounge"), get("/v1/records?board=lounge"),
        get("/v1/lounge").catch(() => null)]);   // an older server has no such page
      const list = (rows, value, empty) => rows.length ? `<ol class="list">${rows.map((p) =>
        `<li>${playerLink(p.id, p.name)}<span class="v">${value(p)}</span></li>`).join("")}</ol>` : `<p class="note">${empty}</p>`;
      // the API counts hours in UTC: shown in the visitor's own time
      const shift = Math.round(-new Date().getTimezoneOffset() / 60);
      const local = Array.from({ length: 24 }, (_, h) => rec.hours[((h - shift) % 24 + 24) % 24]);
      const peak = Math.max(1, ...local);
      const nowHtml = (d) => `${lobbyTiles(d, false)}${loungeRooms(d)}`;
      const inside = (d) => many(d.players, "player", "players");
      return [`<div class="t-lounge"><h1>Fighting Lounge</h1>
        <p class="lead">Five lobbies, each a lounge of up to ${now ? now.capacity || 32 : 32} players. The cabinets are winner-stays: two players sit down, the winner keeps the seat and the next in line steps up. Cabinet matches have their own rating board.</p>
        ${now ? `<section class="panel"><div class="head"><h2>In the lounge now</h2><span class="livedot" id="loungecount">${inside(now)}</span></div>
          <div id="loungenow" aria-live="polite">${nowHtml(now)}</div></section>` : ""}
        <div class="grid cols3">
          ${section("Longest win streaks", list(rec.bestStreak, (p) => p.bestStreak + " wins", "No streaks yet."))}
          ${section("On a streak now", list(rec.streak.filter((p) => p.streak > 1), (p) => p.streak + " wins", "Nobody is on a streak."))}
          ${section("Most cabinet matches", list(rec.games, (p) => num(p.games), "No cabinet matches yet."))}
        </div>
        ${section("Lounge rating: top players", boardTable(board.players.slice(0, 10), false), { flush: true, side: more("#/leaderboard/lounge", "Full board") })}
        ${section("Busiest hours", `<p class="dim flat">Cabinet matches of the last 30 days by the hour they ended, in your time.</p>
          <div class="hours" role="img" aria-label="Cabinet matches by hour of the day">${local.map((n, h) =>
            `<i style="height:${pct(n, peak)}%" title="${h}:00 – ${n} matches"></i>`).join("")}</div>
          <div class="hourlabels" aria-hidden="true">${local.map((_, h) => `<span>${h % 3 === 0 ? h : ""}</span>`).join("")}</div>`)}</div>`,
      // the lounge changes by the second
      () => live("loungenow", "/v1/lounge", (el, d) => {
        el.innerHTML = nowHtml(d);
        const count = document.getElementById("loungecount");
        if (count) count.textContent = inside(d);
      })];
    },

    async tournaments() {
      title("Tournaments");
      return [`<h1>Tournaments</h1><p class="lead">No tournament is announced right now. Brackets and results will appear here.</p>`];
    },
  };

  // ---- routing
  async function route() {
    const parts = location.hash.replace(/^#\/?/, "").split("/").filter(Boolean).map(decodeURIComponent);
    const name = parts[0] || "home";
    const page = Object.prototype.hasOwnProperty.call(pages, name) ? pages[name] : null;
    for (const a of document.querySelectorAll("#nav a")) {
      if (a.dataset.nav === name) a.setAttribute("aria-current", "page"); else a.removeAttribute("aria-current");
    }
    const mine = ++visit;
    if (!page) { title("Not found"); fail({ status: 404 }); return; }
    loading();
    try {
      const [html, after] = await page(...parts.slice(1));
      if (mine !== visit) return;
      main.removeAttribute("aria-busy");
      show(html);
      if (after) after();
      window.scrollTo(0, 0);
    } catch (e) {
      if (mine !== visit) return;
      main.removeAttribute("aria-busy");
      fail(e);
    }
  }
  window.addEventListener("hashchange", route);
  route();

  // ---- search
  const form = document.getElementById("search"), q = document.getElementById("q"), found = document.getElementById("found");
  let timer = 0, asked = 0;
  function close() { found.hidden = true; q.setAttribute("aria-expanded", "false"); }
  async function search() {
    const text = q.value.trim();
    if (text.length < 2) { close(); return; }
    const mine = ++asked;
    let html;
    try {
      const d = await get("/v1/search?q=" + encodeURIComponent(text));
      html = d.players.length ? d.players.map((p) => `<li><a href="#/player/${esc(p.id)}">${esc(p.name)}</a></li>`).join("")
        : `<li><span>No player with that name has a result yet.</span></li>`;
    } catch { html = `<li><span>Search is not available right now.</span></li>`; }
    if (mine !== asked) return;
    found.innerHTML = html;
    found.hidden = false;
    q.setAttribute("aria-expanded", "true");
  }
  q.addEventListener("input", () => { clearTimeout(timer); timer = setTimeout(search, 250); });
  form.addEventListener("submit", (e) => { e.preventDefault(); const first = found.querySelector("a"); if (first) { location.hash = first.getAttribute("href"); close(); q.blur(); } else search(); });
  found.addEventListener("click", (e) => { if (e.target.closest("a")) { close(); q.value = ""; } });
  document.addEventListener("click", (e) => { if (!form.contains(e.target)) close(); });
  q.addEventListener("keydown", (e) => { if (e.key === "Escape") close(); });
})();
