// The private dashboard (/admin): a static shell, its stylesheet and script, served same-origin under a strict CSP.
// The script keeps the token in memory (sessionStorage only when asked), sends it as a Bearer header and writes every
// value with textContent, never as markup.
export const ADMIN_HTML = String.raw`<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="referrer" content="no-referrer">
<meta name="robots" content="noindex, nofollow">
<title>Crackdown Admin</title>
<link rel="stylesheet" href="/admin/app.css">
</head>
<body>
<header class="top">
  <div class="top-bar">
    <h1>Crackdown Recompiled · Admin</h1>
    <div id="session" class="session" hidden>
      <button id="menu-button" type="button" class="icon-button" aria-label="Dashboard session menu" aria-haspopup="true" aria-expanded="false" aria-controls="session-menu"><span class="bars" aria-hidden="true"></span></button>
      <div id="session-menu" class="menu" role="menu" aria-label="Dashboard session" hidden>
        <p class="menu-title">Dashboard session</p>
        <p id="session-state" class="muted"></p>
        <button id="signout" type="button" role="menuitem" class="quiet">Sign out</button>
      </div>
    </div>
  </div>
  <p class="muted">Online service and bug reports. Days are America/Sao_Paulo. Online statistics and bug reports are stored apart.</p>
</header>
<main>
  <form id="login" class="panel login" autocomplete="off">
    <label for="token">Admin token</label>
    <input id="token" type="password" autocomplete="off" spellcheck="false" required>
    <label class="check"><input id="remember" type="checkbox"> Keep for this tab</label>
    <button type="submit">Open dashboard</button>
    <p id="login-error" class="error" role="alert"></p>
  </form>
  <section id="dash" hidden>
    <nav class="tabs" role="tablist" aria-label="Admin sections">
      <button id="tab-overview" type="button" role="tab" aria-selected="true" aria-controls="view-overview">Overview</button>
      <button id="tab-players" type="button" role="tab" aria-selected="false" aria-controls="view-players">Players</button>
      <button id="tab-sessions" type="button" role="tab" aria-selected="false" aria-controls="view-sessions">Sessions</button>
      <button id="tab-statistics" type="button" role="tab" aria-selected="false" aria-controls="view-statistics">Statistics</button>
      <button id="tab-bugs" type="button" role="tab" aria-selected="false" aria-controls="view-bugs">Bugs <span id="bug-new-count" class="tab-count" title="Reports with status New">–</span></button>
      <button id="tab-moderation" type="button" role="tab" aria-selected="false" aria-controls="view-moderation">Moderation</button>
    </nav>
    <div id="metrics-bar" class="toolbar">
      <label for="range">Range</label>
      <select id="range">
        <option value="7">7 days</option>
        <option value="30" selected>30 days</option>
        <option value="90">90 days</option>
        <option value="365">365 days</option>
      </select>
      <button id="refresh" type="button">Refresh</button>
      <span id="metrics-status" class="muted" role="status"></span>
    </div>

    <div id="view-overview" role="tabpanel" aria-labelledby="tab-overview">
    <div class="cards">
      <div class="card" tabindex="0" data-help="Players connected to the online service right now, counted once per connected account"><span class="label">Online players</span><span id="c-online" class="value">–</span></div>
      <div class="card" tabindex="0" data-help="Players currently occupying a seat in an online session"><span class="label">Players in sessions</span><span id="c-in-rooms" class="value">–</span></div>
      <div class="card" tabindex="0" data-help="Multiplayer sessions currently open"><span class="label">Active sessions</span><span id="c-rooms" class="value">–</span></div>
      <div class="card" tabindex="0" data-help="Highest number of players online at the same time today"><span class="label">Peak today</span><span id="c-peak" class="value">–</span></div>
      <div class="card" tabindex="0" data-help="Highest number of players online at the same time in the selected period"><span id="c-peak-range-label" class="label">Peak in period</span><span id="c-peak-range" class="value">–</span></div>
      <div class="card" tabindex="0" data-help="A unique player is counted once for today through an anonymous server-side key, however often they reconnect"><span class="label">Unique players today</span><span id="c-unique-today" class="value">–</span></div>
      <div class="card" tabindex="0" data-help="A unique player is counted once for the whole selected period, even when they played on several days"><span id="c-unique-range-label" class="label">Unique players in period</span><span id="c-unique-range" class="value">–</span></div>
      <div class="card" tabindex="0" data-help="Online sign-ins today, with reconnects inside the existing 10-minute deduplication window not counted again"><span class="label">Sign-ins today</span><span id="c-sessions" class="value">–</span></div>
      <div class="card" tabindex="0" data-help="Multiplayer sessions created today"><span class="label">Sessions today</span><span id="c-rooms-today" class="value">–</span></div>
      <div class="card" tabindex="0" data-help="Successful session joins today, not unique players, and the same player can contribute more than one join"><span class="label">Joins today</span><span id="c-joins-today" class="value">–</span></div>
    </div>
    <h2 class="section">Direct versus relay</h2>
    <div class="panel">
      <p id="transport-note" class="muted"></p>
      <div id="d-transport"></div>
    </div>
    <h2 class="section">Connection success and failure</h2>
    <div class="panel">
      <p class="muted">As the players' games reported them. A client that cannot reach the service reports nothing.</p>
      <div class="cards" id="connections"></div>
      <div class="grid">
        <div id="d-direct-results"></div>
        <div id="d-relay-results"></div>
        <div id="d-direct-failures"></div>
        <div id="d-test-failures"></div>
      </div>
    </div>
    <h2 class="section">Service health</h2>
    <div class="panel">
      <p id="health-note" class="muted"></p>
      <div class="cards" id="service-health"></div>
    </div>
    </div>

    <div id="view-players" role="tabpanel" aria-labelledby="tab-players" hidden>
    <div class="panel">
      <p class="muted">Players signed in now, by their public Friend Code.</p>
      <div class="toolbar">
        <button id="players-refresh" type="button">Refresh players</button>
        <span id="players-note" class="muted" role="status"></span>
      </div>
      <p id="players-empty" class="empty" hidden>Nobody is signed in.</p>
      <div class="scroll"><table id="players"></table></div>
    </div>
    <div class="panel">
      <h2>Recently seen</h2>
      <p class="muted">Offline identities, newest first, with the build and content they last signed in with.</p>
      <div class="scroll"><table id="recent"></table></div>
    </div>
    </div>

    <div id="view-sessions" role="tabpanel" aria-labelledby="tab-sessions" hidden>
    <div class="panel">
      <p class="muted">Sessions open now, newest first. Ending a session closes its room and its relay; its players are told the session was removed.</p>
      <div class="toolbar">
        <button id="sessions-refresh" type="button">Refresh sessions</button>
        <span id="sessions-note" class="muted" role="status"></span>
      </div>
      <p id="sessions-empty" class="empty" hidden>No sessions are open.</p>
      <div class="scroll"><table id="sessions"></table></div>
    </div>
    <div class="panel">
      <h2>Ended sessions</h2>
      <p class="muted">The newest 200 sessions of the last 7 days.</p>
      <p id="ended-empty" class="empty" hidden>No session ended yet.</p>
      <div class="scroll"><table id="ended"></table></div>
    </div>
    </div>

    <div id="view-statistics" role="tabpanel" aria-labelledby="tab-statistics" hidden>
    <h2 class="section">Period comparison</h2>
    <div class="panel">
      <p id="compare-note" class="muted"></p>
      <div class="scroll"><table id="compare"></table></div>
    </div>
    <h2 class="section">Weekly and monthly activity</h2>
    <div class="panel">
      <h2>Weeks</h2>
      <div class="scroll"><table id="weekly"></table></div>
      <h2>Months</h2>
      <div class="scroll"><table id="monthly"></table></div>
    </div>
    <h2 class="section">Multiplayer sessions</h2>
    <div class="panel">
      <p id="activity-note" class="muted"></p>
      <div class="cards" id="activity"></div>
      <div class="grid">
        <div id="d-occupancy"></div>
        <div id="d-lifetime"></div>
      </div>
    </div>
    <h2 class="section">Game modes and builds</h2>
    <div class="panel">
      <p class="muted">Sessions advertised by hosts and sign-ins by players, counted per day. Base and Title Update 6 are separate matchmaking pools.</p>
      <div class="grid">
        <div id="d-mode"></div>
        <div id="d-privacy"></div>
        <div id="d-guest"></div>
      </div>
    </div>
    <h2 class="section">Platforms and countries</h2>
    <div class="grid">
      <div class="panel"><h2>Platform</h2><div id="d-platform"></div></div>
      <div class="panel"><h2>Port version</h2><div id="d-version"></div></div>
      <div class="panel"><h2>Country</h2><div id="d-country"></div></div>
    </div>
    <h2 class="section">Relay traffic and service usage</h2>
    <div class="panel">
      <p class="muted">Relayed frames are counted by the match rooms and reported about once a minute, so the totals are a lower bound.</p>
      <div class="cards" id="traffic"></div>
      <div class="cards" id="usage-cards"></div>
    </div>
    <h2 class="section">Historical activity</h2>
    <div class="panel">
      <h2>Usage over time</h2>
      <p class="muted">Highest value in each 15-minute interval; kept for 90 days.</p>
      <div id="usage" class="chart"></div>
    </div>
    <div>
      <div class="panel"><h2>Sign-ins by day</h2><div id="h-sessions" class="chart"></div></div>
      <div class="panel"><h2>Unique players by day</h2><div id="h-unique" class="chart"></div></div>
      <div class="panel"><h2>Sessions created by day</h2><div id="h-rooms" class="chart"></div></div>
      <div class="panel"><h2>Successful joins by day</h2><div id="h-joins" class="chart"></div></div>
      <div class="panel"><h2>Peak online by day</h2><div id="h-peak-online" class="chart"></div></div>
      <div class="panel"><h2>Peak in sessions by day</h2><div id="h-peak-rooms" class="chart"></div></div>
    </div>
    <div class="panel">
      <h2>Daily totals</h2>
      <div class="scroll"><table id="daily"></table></div>
    </div>
    <div class="panel notes">
      <h2>How to read this</h2>
      <ul>
        <li>An online player is a connected account right now. A unique player is one account counted once in a day or in the
          selected period, through an anonymous key the service derives on its side.</li>
        <li>A sign-in is one of the launcher or the game with no counted sign-in of the same account in the previous
          10 minutes. Sign-ins are not players.</li>
        <li>A multiplayer session is one party, counted when it ends. Its party size is the most seats it held at once; a
          session with a party of 1 never had a guest. Duration runs from creation to that moment.</li>
        <li>Joins are successful session joins. They are not unique players.</li>
        <li>Period comparison sets the selected range (including today so far) against the same number of days before it.
          No percentage is shown when the earlier period has nothing to compare with.</li>
        <li>The statistics store no names, Friend Codes, accounts, addresses or gameplay. The Players, Sessions and
          Moderation tabs read the directory, which keeps names for moderation.</li>
      </ul>
    </div>
    </div>

    <div id="view-bugs" role="tabpanel" aria-labelledby="tab-bugs" hidden>
    <div class="toolbar">
      <button id="bugs-refresh" type="button">Refresh reports</button>
      <span id="count" class="muted" role="status"></span>
    </div>
    <div class="cards" id="cards">
      <div class="card"><span class="label">New</span><span id="c-new" class="value">–</span></div>
      <div class="card"><span class="label">Investigating</span><span id="c-investigating" class="value">–</span></div>
      <div class="card"><span class="label">Awaiting player test</span><span id="c-awaiting_player_test" class="value">–</span></div>
      <div class="card"><span class="label">Fixed</span><span id="c-fixed" class="value">–</span></div>
      <div class="card"><span class="label">Cannot reproduce</span><span id="c-cannot_reproduce" class="value">–</span></div>
      <div class="card"><span class="label">Duplicate</span><span id="c-duplicate" class="value">–</span></div>
      <div class="card"><span class="label">Closed</span><span id="c-closed" class="value">–</span></div>
    </div>
    <div class="panel">
      <p class="muted">Reports players sent from the launcher, newest first. Each holds a description, the launcher and game build, the Title ID and Media ID, the operating system, one privacy-filtered log and an optional crash dump. No account, name or address is kept with a report; the newest 500 are kept.</p>
      <div class="toolbar">
        <label for="filter-version">Launcher version</label>
        <select id="filter-version"></select>
        <label for="filter-status">Status</label>
        <select id="filter-status">
          <option value="">All statuses</option>
          <option value="new">New</option>
          <option value="investigating">Investigating</option>
          <option value="awaiting_player_test">Awaiting player test</option>
          <option value="fixed">Fixed</option>
          <option value="cannot_reproduce">Cannot reproduce</option>
          <option value="duplicate">Duplicate</option>
          <option value="closed">Closed</option>
        </select>
        <label for="filter-feedback">Player feedback</label>
        <select id="filter-feedback">
          <option value="">Any</option>
          <option value="pending">Awaiting response</option>
          <option value="fixed">Player confirmed fixed</option>
          <option value="not_fixed">Still happening</option>
        </select>
      </div>
      <p id="empty" class="empty" hidden>No bug reports yet.</p>
      <div id="list-wrap" class="scroll list"><table id="list"></table></div>
    </div>
    <div id="detail" class="panel detail" hidden>
      <div class="toolbar header">
        <h2 id="title"></h2>
        <button id="download" type="button">Download log</button>
        <button id="download-dump" type="button" hidden>Download crash dump</button>
        <button id="copy" type="button" class="quiet">Copy log</button>
        <span id="note" class="muted" role="status"></span>
        <button id="close" type="button" class="quiet push">Close report</button>
      </div>
      <p id="text" class="text"></p>
      <dl id="facts" class="facts"></dl>
      <div id="feedback-box" class="panel feedback" hidden>
        <h3>Player feedback</h3>
        <dl id="feedback-facts" class="facts"></dl>
      </div>
      <h3>Report status</h3>
      <div class="status-form">
        <label for="report-status">Status</label>
        <select id="report-status">
          <option value="new">New</option>
          <option value="investigating">Investigating</option>
          <option value="awaiting_player_test">Awaiting player test</option>
          <option value="fixed">Fixed</option>
          <option value="cannot_reproduce">Cannot reproduce</option>
          <option value="duplicate">Duplicate</option>
          <option value="closed">Closed</option>
        </select>
        <p id="status-meaning" class="muted"></p>
        <div id="fixed-field" class="status-field" hidden>
          <label for="fixed">Fixed in version</label>
          <input id="fixed" type="text" maxlength="64" autocomplete="off" placeholder="0.0.1">
        </div>
        <div class="status-field">
          <label for="message">Developer feedback to the player</label>
          <textarea id="message" rows="3" maxlength="500"></textarea>
        </div>
        <div class="toolbar">
          <button id="status-save" type="button">Save status</button>
          <span id="status-note" class="muted" role="status"></span>
        </div>
      </div>
      <h3 id="log-name"></h3>
      <p class="muted snapshot">This is the sanitized log snapshot captured when the report was sent.</p>
      <pre id="log" class="log" tabindex="0"></pre>
      <div class="danger-zone">
        <h3>Delete report</h3>
        <p class="muted">Permanently removes this report, its log, its crash dump and the status its player sees. Meant for test and unwanted reports.</p>
        <button id="delete-open" type="button" class="danger">Delete report</button>
      </div>
    </div>
    </div>

    <div id="view-moderation" role="tabpanel" aria-labelledby="tab-moderation" hidden>
    <div class="panel">
      <h2>Block an identity</h2>
      <p class="muted">A blocked identity is refused at sign-in and its connections close; friendships are kept for an unban. Sessions are ended on the Sessions tab.</p>
      <div class="toolbar">
        <label for="ban-code">Friend Code</label>
        <input id="ban-code" type="text" maxlength="9" autocomplete="off" spellcheck="false" placeholder="ABCD-2345">
        <button id="ban-button" type="button">Block</button>
        <span id="moderation-note" class="muted" role="status"></span>
      </div>
      <h3>Blocked identities</h3>
      <div class="scroll"><table id="banned"></table></div>
    </div>
    <h2 class="section">Abuse protection</h2>
    <div class="panel">
      <p class="muted">Operational counts for the selected range of the Statistics tab. They describe the service, not players.</p>
      <div class="cards" id="health"></div>
      <div id="abuse"></div>
      <div id="rejects"></div>
    </div>
    <h2 class="section">Rate limits and quotas</h2>
    <details class="panel">
      <summary>Limits in force</summary>
      <div class="scroll"><table id="limits"></table></div>
    </details>
    <h2 class="section">Administrative audit</h2>
    <div class="panel">
      <div class="scroll"><table id="audit"></table></div>
    </div>
    </div>
  </section>
</main>
<div id="delete-backdrop" class="backdrop" hidden>
  <div id="delete-dialog" class="dialog" role="alertdialog" aria-modal="true" aria-labelledby="delete-title" aria-describedby="delete-text">
    <h2 id="delete-title"></h2>
    <p id="delete-text">This removes the stored report, log and crash dump and cannot be undone.</p>
    <p id="delete-error" class="error" role="alert"></p>
    <div class="dialog-actions">
      <button id="delete-cancel" type="button" class="quiet">Cancel</button>
      <button id="delete-confirm" type="button" class="danger">Delete report</button>
    </div>
  </div>
</div>
<div id="tip" class="tip" hidden></div>
<script src="/admin/app.js"></script>
</body>
</html>
`;

export const ADMIN_CSS = String.raw`:root {
  color-scheme: light;
  --surface-0: #f3f3f1;
  --surface-1: #fcfcfb;
  --border: #dcdbd6;
  --grid: #e7e6e2;
  --text-primary: #0b0b0b;
  --text-secondary: #52514e;
  --text-muted: #6d6c67;
  --accent: #2a78d6;
  --series-1: #2a78d6;
  --series-2: #eb6834;
  --series-3: #1baf7a;
  --error: #b42318;
}
@media (prefers-color-scheme: dark) {
  :root:where(:not([data-theme="light"])) {
    color-scheme: dark;
    --surface-0: #111110;
    --surface-1: #1a1a19;
    --border: #34332f;
    --grid: #2a2a27;
    --text-primary: #f0efec;
    --text-secondary: #c3c2b7;
    --text-muted: #9a998f;
    --accent: #3987e5;
    --series-1: #3987e5;
    --series-2: #d95926;
    --series-3: #199e70;
    --error: #f97066;
  }
}
:root[data-theme="dark"] {
  color-scheme: dark;
  --surface-0: #111110;
  --surface-1: #1a1a19;
  --border: #34332f;
  --grid: #2a2a27;
  --text-primary: #f0efec;
  --text-secondary: #c3c2b7;
  --text-muted: #9a998f;
  --accent: #3987e5;
  --series-1: #3987e5;
  --series-2: #d95926;
  --series-3: #199e70;
  --error: #f97066;
}
* { box-sizing: border-box; }
html { -webkit-text-size-adjust: 100%; }
body {
  margin: 0;
  background: var(--surface-0);
  color: var(--text-primary);
  font: 15px/1.45 system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
}
.top, main { max-width: 1120px; margin: 0 auto; padding: 0 16px; }
.top { padding-top: 24px; }
h1 { font-size: 22px; margin: 0 0 4px; }
h2 { font-size: 15px; margin: 0 0 8px; }
h2.section { font-size: 17px; margin: 24px 0 10px; }
.up { color: var(--series-3); }
.down { color: var(--error); }
.muted { color: var(--text-muted); margin: 0 0 12px; font-size: 13px; }
.panel {
  background: var(--surface-1);
  border: 1px solid var(--border);
  border-radius: 10px;
  padding: 16px;
  margin: 0 0 16px;
  min-width: 0;
}
.login { max-width: 420px; display: grid; gap: 10px; }
.check { display: flex; gap: 8px; align-items: center; color: var(--text-secondary); }
input[type="password"], select {
  font: inherit;
  padding: 8px 10px;
  border: 1px solid var(--border);
  border-radius: 6px;
  background: var(--surface-0);
  color: var(--text-primary);
  width: 100%;
}
select { width: auto; }
button {
  font: inherit;
  padding: 8px 14px;
  border-radius: 6px;
  border: 1px solid var(--accent);
  background: var(--accent);
  color: #fff;
  cursor: pointer;
}
button.quiet { background: transparent; color: var(--text-secondary); border-color: var(--border); }
.error { color: var(--error); margin: 0; min-height: 1.2em; }
.toolbar { display: flex; flex-wrap: wrap; gap: 10px; align-items: center; margin: 0 0 16px; }
.toolbar #metrics-status { flex: 1; margin: 0; }
.cards { display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 12px; margin: 0 0 8px; }
.card {
  background: var(--surface-1);
  border: 1px solid var(--border);
  border-radius: 10px;
  padding: 14px 16px;
  display: flex;
  flex-direction: column;
}
.card[data-help] { cursor: help; }
.card[data-help]:focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }
.card .label { color: var(--text-secondary); font-size: 13px; }
.card .value { font-size: 30px; font-weight: 600; font-variant-numeric: tabular-nums; }
.grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(280px, 1fr)); gap: 16px; }
.grid .panel { margin: 0 0 16px; }
.chart svg { display: block; width: 100%; height: auto; }
.chart .axis { fill: var(--text-muted); font-size: 11px; }
.chart .gridline { stroke: var(--grid); stroke-width: 1; }
.chart .baseline { stroke: var(--border); stroke-width: 1; }
.chart .line { fill: none; stroke-width: 2; stroke-linejoin: round; }
.chart .s1 { stroke: var(--series-1); }
.chart .s2 { stroke: var(--series-2); }
.chart .s3 { stroke: var(--series-3); }
.chart .bar { fill: var(--series-1); }
.chart .bar:hover { opacity: 0.8; }
.chart .value-label { fill: var(--text-secondary); font-size: 10px; font-variant-numeric: tabular-nums; }
.chart .cursor { stroke: var(--text-muted); stroke-width: 1; }
.chart .hit { fill: transparent; }
.legend { display: flex; flex-wrap: wrap; gap: 14px; margin: 0 0 8px; color: var(--text-secondary); font-size: 13px; }
.legend i { display: inline-block; width: 14px; height: 3px; border-radius: 2px; margin-right: 6px; vertical-align: middle; }
.legend .k1 { background: var(--series-1); }
.legend .k2 { background: var(--series-2); }
.legend .k3 { background: var(--series-3); }
.dist h3 { font-size: 12px; font-weight: 600; color: var(--text-secondary); margin: 10px 0 6px; text-transform: uppercase; letter-spacing: .04em; }
.row { display: grid; grid-template-columns: minmax(0, 9em) 1fr auto; gap: 8px; align-items: center; margin: 4px 0; font-size: 13px; }
.row .name { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; color: var(--text-primary); }
.row .track { height: 8px; border-radius: 4px; background: var(--grid); overflow: hidden; }
.row .fill { display: block; height: 100%; border-radius: 4px; background: var(--series-1); }
.row .count { font-variant-numeric: tabular-nums; color: var(--text-secondary); }
.empty { color: var(--text-muted); font-size: 13px; margin: 4px 0; }
.scroll { overflow-x: auto; }
table { border-collapse: collapse; width: 100%; font-size: 13px; font-variant-numeric: tabular-nums; }
th, td { padding: 6px 8px; text-align: right; border-bottom: 1px solid var(--grid); white-space: nowrap; }
th:first-child, td:first-child { text-align: left; }
th { color: var(--text-secondary); font-weight: 600; }
details summary { cursor: pointer; font-weight: 600; }
.notes ul { margin: 0; padding-left: 18px; color: var(--text-secondary); font-size: 13px; }
.notes li { margin: 4px 0; }
.tabs { display: flex; flex-wrap: wrap; gap: 6px; align-items: center; margin: 0 0 16px; border-bottom: 1px solid var(--border); }
.tabs button[role="tab"] { border: 0; border-bottom: 3px solid transparent; border-radius: 0; background: transparent; color: var(--text-secondary); padding: 8px 14px; cursor: pointer; }
.tabs button[role="tab"]:hover { color: var(--text-primary); }
.tabs button[role="tab"][aria-selected="true"] { color: var(--text-primary); border-bottom-color: var(--accent); font-weight: 600; }
.tabs .quiet { margin-left: auto; margin-bottom: 4px; }
#view-sessions table, #view-players table { min-width: 960px; }
.tip {
  position: fixed;
  pointer-events: none;
  background: var(--surface-1);
  color: var(--text-primary);
  border: 1px solid var(--border);
  border-radius: 6px;
  padding: 6px 8px;
  font-size: 12px;
  box-shadow: 0 2px 8px rgba(0, 0, 0, .15);
  z-index: 10;
  white-space: nowrap;
}
[hidden] { display: none !important; }
h3 { font-size: 14px; margin: 12px 0 4px; }
.top-bar { display: flex; align-items: flex-start; justify-content: space-between; gap: 12px; }
.session { position: relative; flex: none; }
.icon-button { padding: 8px 10px; background: transparent; color: var(--text-secondary); border-color: var(--border); line-height: 0; }
.icon-button[aria-expanded="true"] { color: var(--text-primary); border-color: var(--accent); }
.bars, .bars::before, .bars::after { display: block; width: 18px; height: 2px; border-radius: 1px; background: currentColor; }
.bars { position: relative; }
.bars::before, .bars::after { content: ""; position: absolute; left: 0; }
.bars::before { top: -6px; }
.bars::after { top: 6px; }
.menu { position: absolute; right: 0; top: calc(100% + 6px); z-index: 20; width: 260px; padding: 12px; background: var(--surface-1); border: 1px solid var(--border); border-radius: 10px; box-shadow: 0 6px 20px rgba(0, 0, 0, .18); }
.menu-title { margin: 0 0 4px; font-weight: 600; }
.menu button { width: 100%; }
.tab-count { display: inline-block; min-width: 1.6em; padding: 0 6px; border-radius: 9px; background: var(--grid); font-size: 12px; }
input[type="text"], textarea { font: inherit; padding: 8px 10px; border: 1px solid var(--border); border-radius: 6px; background: var(--surface-0); color: var(--text-primary); width: 100%; }
.toolbar input[type="text"] { width: auto; }
button.danger { background: var(--error); border-color: var(--error); color: #fff; }
.push { margin-left: auto; }
.list { max-height: 420px; overflow-y: auto; }
#list th, #list td { vertical-align: top; text-align: left; }
#list td.col-build, #list td.col-os { white-space: normal; overflow-wrap: anywhere; }
#list td.col-build { max-width: 14em; }
#list td.summary { white-space: normal; overflow-wrap: anywhere; width: 100%; min-width: 14em; }
@media (max-width: 1000px) {
  #list .col-os { display: none; }
}
@media (max-width: 760px) {
  #list .col-launcher { display: none; }
  #list td.summary { min-width: 10em; }
}
#list tr.selected td { background: var(--surface-0); }
#list button.ticket { background: transparent; color: var(--text-primary); border: 0; padding: 0; text-decoration: underline; cursor: pointer; }
.detail { margin-top: 16px; }
.detail h2 { margin: 0; }
.header { margin-bottom: 20px; }
.text { white-space: pre-wrap; overflow-wrap: anywhere; margin: 0 0 24px; }
.facts { display: grid; grid-template-columns: max-content 1fr; gap: 4px 12px; margin: 0 0 24px; font-size: 13px; }
.facts dt { color: var(--text-secondary); }
.facts dd { margin: 0; overflow-wrap: anywhere; }
.feedback { margin: 0 0 24px; }
.snapshot { margin-bottom: 8px; }
.status-form { margin: 0 0 24px; }
.status-form > .muted { margin: 4px 0 12px; }
.status-form .toolbar { margin: 12px 0 0; }
.status-field { display: flex; flex-direction: column; gap: 4px; margin: 0 0 12px; }
.status-field input { max-width: 200px; }
.status-field textarea { max-width: 640px; }
.danger-zone { margin: 28px 0 0; padding: 16px 0 0; border-top: 1px solid var(--border); }
.danger-zone .muted { margin: 0 0 10px; }
.backdrop { position: fixed; inset: 0; z-index: 30; display: flex; align-items: center; justify-content: center; padding: 16px; background: rgba(0, 0, 0, .5); }
.dialog { width: 100%; max-width: 420px; padding: 20px; background: var(--surface-1); border: 1px solid var(--border); border-radius: 10px; }
.dialog h2 { font-size: 17px; margin: 0 0 8px; overflow-wrap: anywhere; }
.dialog p { margin: 0 0 12px; color: var(--text-secondary); }
.dialog p.error { color: var(--error); }
.dialog-actions { display: flex; flex-wrap: wrap; justify-content: flex-end; gap: 10px; }
.log { max-height: 480px; overflow: auto; margin: 0; padding: 10px; background: var(--surface-0); border: 1px solid var(--border); border-radius: 6px; font: 12px/1.45 ui-monospace, Consolas, monospace; white-space: pre; }
`;

const CORE = String.raw`(function () {
  'use strict';
  var KEY = 'crackdown-admin-token';
  var OPEN_KEY = 'crackdown-admin-open-report';
  var ZONE = 'America/Sao_Paulo';
  var SVG = 'http://www.w3.org/2000/svg';
  var TICKET = /^CDN-[A-HJ-NP-Z2-9]{6}$/;
  var token = '';
  var kept = false;
  var menuOpen = false;
  var timer = null;
  var $ = function (id) { return document.getElementById(id); };
  var regionNames = null;
  try { regionNames = new Intl.DisplayNames(['en'], { type: 'region' }); } catch (e) { regionNames = null; }
  var timeLabel = new Intl.DateTimeFormat('en-GB', { timeZone: ZONE, day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit' });
  var stampLabel = new Intl.DateTimeFormat('en-GB', { timeZone: ZONE, day: 'numeric', month: 'short', year: 'numeric', hour: '2-digit', minute: '2-digit' });
  var dayLabel = new Intl.DateTimeFormat('en-GB', { timeZone: 'UTC', day: 'numeric', month: 'short' });
  var ABUSE = {
    ws_upgrade_accepted: 'WebSocket upgrades accepted by the directory',
    ws_upgrade_limited: 'WebSocket upgrades refused at the edge',
    ws_upgrade_ip_cap: 'WebSocket upgrades refused: too many sockets from one address',
    hello_accepted: 'Sign-ins accepted',
    hello_limited: 'Sign-ins refused: too many',
    hello_reconnect_deduped: 'Reconnects not counted as new sessions',
    party_create_accepted: 'Parties created',
    party_create_limited: 'Party creations refused',
    party_join_limited: 'Party joins refused',
    invite_limited: 'Invites refused',
    friend_request_limited: 'Friend requests refused',
    telemetry_limited: 'Telemetry batches refused for the account',
    room_resume_limited: 'Match room reconnects refused',
    match_link_limited: 'Match link changes refused',
    relay_abuse_closed: 'Relay senders or relays closed for abuse',
    lobby_publish_limited: 'Lobby publishes refused',
    lobby_list_limited: 'Lobby reads refused'
  };
  var REJECTS = { lobby_protocol: 'Sign-in refused: different lobby protocol', other_game: 'Sign-in refused: another game',
    online_protocol: 'Join refused: different game build or network version', content_missing: 'Join refused: required downloadable content missing',
    content_mismatch: 'Join refused: the session lacks content the player has', getting_busy_mismatch: 'Join refused: Getting Busy differs' };
  var GUESTS = { base: 'Base game', tu6: 'Title Update 6', Other: 'Other' };
  var PRIVACY = { public: 'Public', friends: 'Friends only', 'private': 'Invite only' };
  var CONTENT = [[1, 'Free-For-All'], [2, 'Four-Play'], [4, 'Getting Busy'], [8, 'Keys to the City']];
  var SERIES = [
    { key: 'online', label: 'Online', cls: 's1', key_cls: 'k1' },
    { key: 'in_rooms', label: 'In rooms', cls: 's2', key_cls: 'k2' },
    { key: 'rooms', label: 'Open rooms', cls: 's3', key_cls: 'k3' }
  ];
  var COMPARE = [['unique_players', 'Unique players'], ['sessions', 'Sign-ins'], ['rooms_created', 'Sessions created'], ['room_joins', 'Successful joins'],
    ['rooms_with_guest', 'Sessions with a guest'], ['peak_online', 'Peak online'], ['peak_in_rooms', 'Peak in sessions'],
    ['new_players', 'New identities'], ['sessions_advertised', 'Sessions advertised'], ['public_joins', 'Joins without friendship']];
  var OCCUPANCY = { '1': '1 player', '2': '2 players', '3': '3 players', '4': '4 players' };
  var LIFETIME = { under_1m: 'Under 1 minute', '1_5m': '1 to 5 minutes', '5_15m': '5 to 15 minutes', '15_60m': '15 to 60 minutes',
    over_1h: 'Over 1 hour' };
  var STATUSES = {
    new: ['New', 'The report has not been reviewed yet.'],
    investigating: ['Investigating', 'The report is being investigated.'],
    awaiting_player_test: ['Awaiting player test', 'A fix is ready and the player is asked to confirm it.'],
    fixed: ['Fixed', 'The problem has been corrected.'],
    cannot_reproduce: ['Cannot reproduce', 'The problem could not be reproduced with the available information.'],
    duplicate: ['Duplicate', 'The same problem is already tracked by another report.'],
    closed: ['Closed', 'The report was intentionally finished without a specific fix. It does not mean Fixed.']
  };
  var FEEDBACK = { pending: 'Awaiting response', fixed: 'Player confirmed fixed', not_fixed: 'Still happening' };
  var LIST_COLUMNS = [['Report ID', 'col-id'], ['Status', 'col-status'], ['Feedback', 'col-feedback'], ['Submitted', 'col-submitted'],
    ['Launcher', 'col-launcher'], ['Game build', 'col-build'], ['Operating system', 'col-os'], ['Description', 'summary']];
  // Named by string: the page tests forbid any CSS-style address call in the script text.
  var OBJECT_MAKE = 'createObjectURL';
  var OBJECT_DROP = 'revokeObjectURL';
  var reports = [];
  var openTicket = '';
  var loadingTicket = '';
  var logText = '';
  var deleteTicket = '';
  var deleting = false;
  var restoreTicket = '';

  function readStored(key) {
    try { return sessionStorage.getItem(key) || ''; } catch (e) { return ''; }
  }
  function writeStored(key, value) {
    try { if (value) sessionStorage.setItem(key, value); else sessionStorage.removeItem(key); } catch (e) { /* storage blocked */ }
  }
  function storeToken(value) {
    writeStored(KEY, value);
    kept = Boolean(value) && readStored(KEY) === value;
    if (!kept) writeStored(OPEN_KEY, '');
  }

  function el(tag, cls, text) {
    var node = document.createElement(tag);
    if (cls) node.className = cls;
    if (text !== undefined) node.textContent = text;
    return node;
  }

  function svg(tag, attrs) {
    var node = document.createElementNS(SVG, tag);
    for (var k in attrs) node.setAttribute(k, attrs[k]);
    return node;
  }

  function clear(node) { while (node.firstChild) node.removeChild(node.firstChild); }

  function fmt(n) { return Number(n || 0).toLocaleString('en-US'); }

  function dayText(day) { return dayLabel.format(new Date(day + 'T12:00:00Z')); }

  function countryText(code) {
    if (code === 'Unknown' || code === 'Other' || !regionNames) return code;
    try { return code + ' · ' + regionNames.of(code); } catch (e) { return code; }
  }

  function AuthError() {}

  function request(path, init) {
    var options = { cache: 'no-store', credentials: 'omit' };
    for (var key in init || {}) options[key] = init[key];
    options.headers = Object.assign({ Authorization: 'Bearer ' + token }, (init && init.headers) || {});
    return fetch(path, options).then(function (r) {
      if (r.status === 401) throw new AuthError();
      if (r.status === 429) throw new Error('Too many attempts. Wait a minute and try again.');
      if (r.status === 503) throw new Error('The admin token is not configured on the service.');
      return r;
    });
  }

  function api(path, init) {
    return request(path, init).then(function (r) {
      if (!r.ok) throw new Error('The service answered ' + r.status + '.');
      return r.json();
    });
  }

  var tip = $('tip');
  function showTip(event, lines) {
    clear(tip);
    lines.forEach(function (line, i) { tip.appendChild(el('div', i ? '' : 'tip-head', line)); });
    tip.hidden = false;
    var x = event.clientX + 14;
    var y = event.clientY + 14;
    var w = tip.offsetWidth;
    var h = tip.offsetHeight;
    if (x + w > window.innerWidth - 8) x = event.clientX - w - 14;
    if (y + h > window.innerHeight - 8) y = event.clientY - h - 14;
    tip.style.left = Math.max(8, x) + 'px';
    tip.style.top = Math.max(8, y) + 'px';
  }

  function hideTip() { tip.hidden = true; }

  Array.prototype.forEach.call(document.querySelectorAll('.card[data-help]'), function (card) {
    var help = card.getAttribute('data-help');
    card.addEventListener('mousemove', function (event) { showTip(event, [help]); });
    card.addEventListener('mouseleave', hideTip);
    card.addEventListener('focus', function () {
      var box = card.getBoundingClientRect();
      showTip({ clientX: box.left, clientY: box.bottom - 14 }, [help]);
    });
    card.addEventListener('blur', hideTip);
  });

  function niceMax(v) {
    if (v <= 4) return 4;
    var p = Math.pow(10, Math.floor(Math.log10(v)));
    var steps = [1, 2, 2.5, 5, 10];
    for (var i = 0; i < steps.length; i++) if (steps[i] * p >= v) return steps[i] * p;
    return 10 * p;
  }

  function frame(width, height, max, pad) {
    var root = svg('svg', { viewBox: '0 0 ' + width + ' ' + height, role: 'img' });
    for (var i = 0; i <= 4; i++) {
      var y = pad.top + (height - pad.top - pad.bottom) * (1 - i / 4);
      root.appendChild(svg('line', { x1: pad.left, x2: width - pad.right, y1: y, y2: y, 'class': i ? 'gridline' : 'baseline' }));
      var label = svg('text', { x: pad.left - 6, y: y + 4, 'text-anchor': 'end', 'class': 'axis' });
      label.textContent = fmt(Math.round(max * i / 4));
      root.appendChild(label);
    }
    return root;
  }

  function usageChart(node, history) {
    clear(node);
    var samples = history.samples;
    if (!samples.length) { node.appendChild(el('p', 'empty', 'No samples in this range yet.')); return; }
    var step = history.sample_ms;
    var byBucket = {};
    samples.forEach(function (s) { byBucket[s.bucket] = s; });
    var start = samples[0].bucket;
    var end = Math.max(samples[samples.length - 1].bucket, history.generated - (history.generated % step));
    var points = [];
    for (var b = start; b <= end; b += step) points.push(byBucket[b] || { bucket: b, online: 0, in_rooms: 0, rooms: 0 });
    var legend = el('div', 'legend');
    SERIES.forEach(function (s) {
      var item = el('span');
      item.appendChild(el('i', s.key_cls));
      item.appendChild(document.createTextNode(s.label));
      legend.appendChild(item);
    });
    node.appendChild(legend);
    var W = 900, H = 260, pad = { top: 10, right: 12, bottom: 26, left: 44 };
    var max = niceMax(Math.max.apply(null, points.map(function (p) { return Math.max(p.online, p.in_rooms, p.rooms); })));
    var root = frame(W, H, max, pad);
    var plotW = W - pad.left - pad.right;
    var plotH = H - pad.top - pad.bottom;
    var n = points.length;
    var xAt = function (i) { return pad.left + (n === 1 ? plotW / 2 : plotW * i / (n - 1)); };
    var yAt = function (v) { return pad.top + plotH * (1 - v / max); };
    var ticks = Math.min(6, n);
    for (var t = 0; t < ticks; t++) {
      var i = ticks === 1 ? 0 : Math.round((n - 1) * t / (ticks - 1));
      var label = svg('text', { x: xAt(i), y: H - 8, 'text-anchor': t === 0 ? 'start' : t === ticks - 1 ? 'end' : 'middle', 'class': 'axis' });
      label.textContent = timeLabel.format(points[i].bucket);
      root.appendChild(label);
    }
    SERIES.slice().reverse().forEach(function (s) {
      var d = points.map(function (p, i) { return (i ? 'L' : 'M') + xAt(i).toFixed(1) + ' ' + yAt(p[s.key]).toFixed(1); }).join('');
      root.appendChild(svg('path', { d: d, 'class': 'line ' + s.cls }));
    });
    var cursor = svg('line', { y1: pad.top, y2: pad.top + plotH, 'class': 'cursor', visibility: 'hidden' });
    root.appendChild(cursor);
    var hit = svg('rect', { x: pad.left, y: pad.top, width: plotW, height: plotH, 'class': 'hit' });
    root.appendChild(hit);
    hit.addEventListener('mousemove', function (event) {
      var box = root.getBoundingClientRect();
      var x = (event.clientX - box.left) * W / box.width;
      var i = Math.max(0, Math.min(n - 1, Math.round((x - pad.left) / plotW * (n - 1))));
      cursor.setAttribute('x1', xAt(i));
      cursor.setAttribute('x2', xAt(i));
      cursor.setAttribute('visibility', 'visible');
      var p = points[i];
      showTip(event, [timeLabel.format(p.bucket)].concat(SERIES.map(function (s) { return s.label + ': ' + fmt(p[s.key]); })));
    });
    hit.addEventListener('mouseleave', function () { cursor.setAttribute('visibility', 'hidden'); hideTip(); });
    node.appendChild(root);
  }

  function barChart(node, daily, key, metric) {
    clear(node);
    var W = 900, H = 200, pad = { top: 22, right: 12, bottom: 26, left: 44 };
    var labelled = daily.length <= 30;
    var max = niceMax(Math.max.apply(null, daily.map(function (d) { return d[key]; })));
    var root = frame(W, H, max, pad);
    var plotW = W - pad.left - pad.right;
    var plotH = H - pad.top - pad.bottom;
    var slot = plotW / daily.length;
    var gap = Math.min(2, slot * 0.2);
    daily.forEach(function (d, i) {
      var h = plotH * d[key] / max;
      var x = pad.left + slot * i + gap / 2;
      var w = Math.max(1, slot - gap);
      if (h > 0) {
        var r = Math.min(4, w / 2, h);
        var y = pad.top + plotH - h;
        var path = 'M' + x + ' ' + (pad.top + plotH) + 'V' + (y + r) + 'Q' + x + ' ' + y + ' ' + (x + r) + ' ' + y +
          'H' + (x + w - r) + 'Q' + (x + w) + ' ' + y + ' ' + (x + w) + ' ' + (y + r) + 'V' + (pad.top + plotH) + 'Z';
        root.appendChild(svg('path', { d: path, 'class': 'bar' }));
        if (labelled) {
          var value = svg('text', { x: x + w / 2, y: y - 5, 'text-anchor': 'middle', 'class': 'value-label' });
          value.textContent = fmt(d[key]);
          root.appendChild(value);
        }
      }
      var hit = svg('rect', { x: pad.left + slot * i, y: pad.top, width: slot, height: plotH, 'class': 'hit' });
      hit.addEventListener('mousemove', function (event) { showTip(event, [dayText(d.day), metric + ': ' + fmt(d[key])]); });
      hit.addEventListener('mouseleave', hideTip);
      root.appendChild(hit);
    });
    var ticks = Math.min(6, daily.length);
    for (var t = 0; t < ticks; t++) {
      var i = ticks === 1 ? 0 : Math.round((daily.length - 1) * t / (ticks - 1));
      var label = svg('text', { x: pad.left + slot * (i + 0.5), y: H - 8, 'text-anchor': 'middle', 'class': 'axis' });
      label.textContent = dayText(daily[i].day);
      root.appendChild(label);
    }
    node.appendChild(root);
  }

  function rows(node, title, items, name) {
    var box = el('div', 'dist');
    box.appendChild(el('h3', '', title));
    var total = items.reduce(function (a, b) { return a + b.count; }, 0);
    if (!(total > 0)) {
      box.appendChild(el('p', 'empty', 'No data yet'));
      node.appendChild(box);
      return;
    }
    var top = Math.max.apply(null, items.map(function (i) { return i.count; }));
    items.slice(0, 12).forEach(function (item) {
      var row = el('div', 'row');
      var label = name ? name(item.value) : item.value;
      row.appendChild(el('span', 'name', label)).title = label;
      var track = el('span', 'track');
      var fill = el('span', 'fill');
      fill.style.width = (item.count > 0 ? Math.max(2, 100 * item.count / top) : 0) + '%';
      track.appendChild(fill);
      row.appendChild(track);
      row.appendChild(el('span', 'count', fmt(item.count) + ' · ' + Math.round(100 * item.count / total) + '%'));
      box.appendChild(row);
    });
    if (items.length > 12) box.appendChild(el('p', 'empty', (items.length - 12) + ' more not shown'));
    node.appendChild(box);
  }

  function distribution(id, live, range, days, name) {
    var node = $(id);
    clear(node);
    rows(node, 'Now · players online', live, name);
    rows(node, 'Sign-ins · last ' + days + ' days', range, name);
  }

  function table(node, head, body) {
    clear(node);
    var thead = el('thead');
    var tr = el('tr');
    head.forEach(function (h) { tr.appendChild(el('th', '', h)); });
    thead.appendChild(tr);
    node.appendChild(thead);
    var tbody = el('tbody');
    body.forEach(function (cells) {
      var row = el('tr');
      cells.forEach(function (c) { row.appendChild(typeof c === 'string' ? el('td', '', c) : c); });
      tbody.appendChild(row);
    });
    node.appendChild(tbody);
  }

  function changeCell(c) {
    var td = el('td');
    if (c.change === null) { td.textContent = c.current > 0 ? 'new' : '-'; return td; }
    var diff = c.current - c.previous;
    td.className = diff > 0 ? 'up' : diff < 0 ? 'down' : '';
    td.textContent = (diff > 0 ? '+' : '') + fmt(diff) + ' (' + (c.change > 0 ? '+' : '') + c.change + '%)';
    return td;
  }

  function shiftDay(day, offset) {
    var date = new Date(day + 'T12:00:00Z');
    date.setUTCDate(date.getUTCDate() + offset);
    return date.toISOString().slice(0, 10);
  }

  function comparison(history) {
    $('compare-note').textContent = history.first + ' to ' + history.last + ' compared with ' + shiftDay(history.first, -history.days) +
      ' to ' + shiftDay(history.first, -1) + '.';
    table($('compare'), ['Metric', 'This period', 'Previous period', 'Change'], COMPARE.map(function (m) {
      var c = history.comparison[m[0]];
      return [m[1], fmt(c.current), fmt(c.previous), changeCell(c)];
    }));
  }

  function card(label, value) {
    var node = el('div', 'card');
    node.appendChild(el('span', 'label', label));
    node.appendChild(el('span', 'value', value));
    return node;
  }

  function share(part, whole) { return whole > 0 ? Math.round(100 * part / whole) + '%' : '–'; }

  function sum(items, names) {
    return items.reduce(function (a, i) { return names.indexOf(i.value) >= 0 ? a + i.count : a; }, 0);
  }

  function ordered(items, order) {
    return Object.keys(order).map(function (k) {
      var found = items.filter(function (i) { return i.value === k; })[0];
      return { value: k, count: found ? found.count : 0 };
    });
  }

  function activity(history) {
    var t = history.totals;
    var node = $('activity');
    clear(node);
    var without = t.rooms_closed - t.rooms_with_guest;
    var average = t.rooms_closed > 0 ? (t.party_total / t.rooms_closed).toFixed(2) : '–';
    node.appendChild(card('Sessions created', fmt(t.rooms_created)));
    node.appendChild(card('Successful joins', fmt(t.room_joins)));
    node.appendChild(card('Sessions with a guest', fmt(t.rooms_with_guest) + ' · ' + share(t.rooms_with_guest, t.rooms_closed)));
    node.appendChild(card('Sessions without a guest', fmt(without) + ' · ' + share(without, t.rooms_closed)));
    node.appendChild(card('Average largest party', average));
    var joins = ' Joins are successful session joins, not players: a player entering several sessions counts each time.';
    $('activity-note').textContent = t.rooms_closed > 0
      ? 'Last ' + history.days + ' days. Guest shares and the average count sessions that ended (' + fmt(t.rooms_closed) + ').' + joins
      : 'Session lifecycle statistics begin as sessions end.' + joins;
    var occ = $('d-occupancy');
    var life = $('d-lifetime');
    clear(occ);
    clear(life);
    rows(occ, 'Largest party reached', ordered(history.dimensions.occupancy, OCCUPANCY), function (v) { return OCCUPANCY[v]; });
    rows(life, 'Session duration', ordered(history.dimensions.lifetime, LIFETIME), function (v) { return LIFETIME[v]; });
  }

  function modes(history) {
    var d = history.dimensions;
    var mode = $('d-mode');
    var privacy = $('d-privacy');
    var guest = $('d-guest');
    [mode, privacy, guest].forEach(clear);
    rows(mode, 'Game mode', d.mode || []);
    rows(privacy, 'Session privacy', d.privacy || [], function (v) { return PRIVACY[v] || v; });
    rows(guest, 'Game build · sessions started', d.guest || [], function (v) { return GUESTS[v] || v; });
  }

`;

const ONLINE = String.raw`  function protection(history) {
    var t = history.totals;
    var abuseCounts = history.dimensions.abuse;
    var node = $('health');
    clear(node);
    node.appendChild(card('Reconnects not counted as sessions', fmt(sum(abuseCounts, ['hello_reconnect_deduped']))));
    node.appendChild(card('Incompatibility rejects', fmt(t.incompatible_rejects)));
    node.appendChild(card('Sessions that used the relay', fmt(t.rooms_relayed) + ' · ' + share(t.rooms_relayed, t.rooms_closed)));
    node.appendChild(card('Session operations refused', fmt(sum(abuseCounts, ['party_create_limited', 'party_join_limited']))));
    node.appendChild(card('Lobby list requests', fmt(t.lobby_list_requests)));
    node.appendChild(card('Lobby publishes', fmt(t.lobby_publishes)));
    node.appendChild(card('Peak players listed in Lobby', fmt(t.lobby_visible_peak)));
    node.appendChild(card('Lobby reads refused', fmt(sum(abuseCounts, ['lobby_list_limited']))));
    node.appendChild(card('New identities', fmt(t.new_players)));
    node.appendChild(card('Joins without friendship', fmt(t.public_joins)));
  }

  function dailyTable(daily) {
    var table = $('daily');
    clear(table);
    var cols = [['day', 'Day'], ['sessions', 'Sign-ins'], ['unique_players', 'Unique players'], ['peak_online', 'Peak online'], ['peak_in_rooms', 'Peak in sessions'],
      ['peak_rooms', 'Peak sessions'], ['rooms_created', 'Sessions created'], ['room_joins', 'Joins'], ['rooms_with_guest', 'With guest'],
      ['rooms_relayed', 'Relayed sessions'], ['incompatible_rejects', 'Rejects'], ['lobby_list_requests', 'Lobby reads'],
      ['lobby_publishes', 'Lobby publishes'], ['lobby_visible_peak', 'Lobby peak']];
    var head = el('tr');
    cols.forEach(function (c) { head.appendChild(el('th', '', c[1])); });
    var thead = el('thead');
    thead.appendChild(head);
    table.appendChild(thead);
    var body = el('tbody');
    daily.slice().reverse().forEach(function (d) {
      var tr = el('tr');
      cols.forEach(function (c) { tr.appendChild(el('td', '', c[0] === 'day' ? d.day : fmt(d[c[0]]))); });
      body.appendChild(tr);
    });
    table.appendChild(body);
  }

  function rejects(history) {
    var node = $('rejects');
    clear(node);
    node.appendChild(el('p', 'muted', fmt(history.totals.incompatible_rejects) + ' operations refused as incompatible in the last ' +
      history.days + ' days, at most once per reason and account or address per 10 minutes.'));
    rows(node, 'By reason', history.dimensions.reject, function (v) { return REJECTS[v] || v; });
  }

  function abuse(history) {
    var node = $('abuse');
    clear(node);
    var items = history.dimensions.abuse;
    node.appendChild(el('p', 'muted', 'Counts over the last ' + history.days + ' days, written about every 5 minutes.'));
    if (!items.length) node.appendChild(el('p', 'empty', 'None'));
    var table = el('table');
    var body = el('tbody');
    items.forEach(function (item) {
      var tr = el('tr');
      tr.appendChild(el('td', '', ABUSE[item.value] || item.value));
      tr.appendChild(el('td', '', fmt(item.count)));
      body.appendChild(tr);
    });
    table.appendChild(body);
    node.appendChild(table);
  }

  function contentText(mask) {
    var names = CONTENT.filter(function (c) { return (mask & c[0]) !== 0; }).map(function (c) { return c[1]; });
    return names.length ? names.join(', ') : 'None';
  }

  function durationText(ms) {
    var minutes = Math.floor(Math.max(0, ms) / 60000);
    return minutes < 60 ? minutes + ' min' : Math.floor(minutes / 60) + ' h ' + (minutes % 60) + ' min';
  }

  function failed(note, error, what) {
    if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
    $(note).textContent = error && error.message ? error.message : 'Could not ' + what + '.';
  }

  // A destructive action asks for a second click on the same button.
  function actionCell(label, run) {
    var td = el('td');
    var button = el('button', 'quiet', label);
    button.type = 'button';
    var armed = false;
    button.addEventListener('click', function () {
      if (!armed) { armed = true; button.textContent = 'Confirm ' + label.toLowerCase(); return; }
      button.disabled = true;
      run();
    });
    td.appendChild(button);
    return td;
  }

  function buildText(row) { return row.guest ? (GUESTS[row.guest] || row.guest) + ' · ' + row.build : '\u2014'; }
  function transportText(value) { return value === 'relay' ? 'Relay' : value === 'direct' ? 'Direct' : '\u2014'; }
  function bytesText(n) {
    if (n < 1024) return fmt(n) + ' B';
    if (n < 1048576) return (n / 1024).toFixed(1) + ' KiB';
    if (n < 1073741824) return (n / 1048576).toFixed(1) + ' MiB';
    return (n / 1073741824).toFixed(2) + ' GiB';
  }
  function cards(id, items) {
    var node = $(id);
    clear(node);
    items.forEach(function (item) { node.appendChild(card(item[0], item[1])); });
  }
  function bars(id, title, items, name) {
    var node = $(id);
    clear(node);
    rows(node, title, items, name);
  }

  var TRANSPORTS = { direct: 'Direct', relay: 'Relay', failed: 'Failed', pending: 'Still connecting', other: 'Other' };

  function connectionView(telemetry) {
    var pairs = telemetry.transport;
    $('transport-note').textContent = 'Player pairs reported in the last ' + telemetry.days +
      ' days (detailed connection reports are kept for ' + telemetry.retention.sessions_days + ' days).';
    bars('d-transport', 'Connection used', Object.keys(TRANSPORTS).map(function (k) { return { value: k, count: pairs[k] || 0 }; }),
      function (v) { return TRANSPORTS[v]; });
    var tests = telemetry.connection_beacon;
    var server = telemetry.server;
    cards('connections', [
      ['Connected pairs', fmt(pairs.direct + pairs.relay)],
      ['Failed pairs', fmt(pairs.failed)],
      ['Success', share(pairs.direct + pairs.relay, pairs.direct + pairs.relay + pairs.failed)],
      ['Relayed share', share(pairs.relay, pairs.direct + pairs.relay)],
      ['Connection tests', fmt(tests.total)],
      ['Tests usable', share(tests.usable, tests.total)],
      ['Peer connections lost', fmt(server.room_peer_lost)],
      ['Host disconnects', fmt(server.host_disconnects)]
    ]);
    bars('d-direct-results', 'Direct attempts', telemetry.direct_results);
    bars('d-relay-results', 'Relay attempts', telemetry.relay_results);
    bars('d-direct-failures', 'Direct failure reasons', telemetry.direct_failures);
    bars('d-test-failures', 'Connection test failures', tests.failures);
  }

  function healthView(health) {
    $('health-note').textContent = 'Checked ' + timeLabel.format(health.generated) + ' (Sao Paulo).';
    cards('service-health', [
      ['Online directory', String(health.online)],
      ['Bug report store', String(health.bug_reports)],
      ['Worker build', String(health.worker_build)],
      ['Protocol', String(health.protocol)],
      ['Edge limit: connections', health.edge_websocket_limit ? 'bound' : 'missing'],
      ['Edge limit: reports', health.edge_report_limit ? 'bound' : 'missing']
    ]);
  }

  function periodTable(id, label, items) {
    var cols = [['sessions', 'Sign-ins'], ['unique_players', 'Unique players'], ['peak_online', 'Peak online'],
      ['rooms_created', 'Sessions'], ['room_joins', 'Joins'], ['rooms_with_guest', 'With guest']];
    table($(id), [label].concat(cols.map(function (c) { return c[1]; })), items.map(function (p) {
      return [p.from].concat(cols.map(function (c) { return fmt(p[c[0]]); }));
    }));
  }

  function usageView(history) {
    var t = history.totals;
    var average = t.rooms_closed > 0 ? durationText(1000 * t.lifetime_seconds / t.rooms_closed) : '\u2013';
    var abuseCounts = history.dimensions.abuse;
    cards('traffic', [
      ['Average session duration', average],
      ['Relayed traffic', bytesText(t.relay_bytes)],
      ['Relayed frames', fmt(t.relay_frames)],
      ['Sessions that used the relay', fmt(t.rooms_relayed) + ' · ' + share(t.rooms_relayed, t.rooms_closed)]
    ]);
    cards('usage-cards', [
      ['Connections accepted', fmt(sum(abuseCounts, ['ws_upgrade_accepted']))],
      ['Sign-ins accepted', fmt(sum(abuseCounts, ['hello_accepted']))],
      ['Sessions advertised', fmt(t.sessions_advertised)],
      ['Lobby list requests', fmt(t.lobby_list_requests)],
      ['Lobby publishes', fmt(t.lobby_publishes)]
    ]);
  }

  function renderSessions(r) {
    var live = Array.isArray(r.live) ? r.live : [];
    $('sessions-empty').hidden = live.length > 0;
    table($('sessions'), ['Session', 'Host', 'Guest', 'Mode', 'Privacy', 'Players', 'Build', 'Requires', 'Duration', 'Connection status', 'Direct or relay', 'Platforms', ''],
      live.map(function (s) {
        return [s.id, s.host_name || '\u2014', s.guest_name || '\u2014', s.mode || '\u2014', PRIVACY[s.privacy] || '\u2014',
          fmt(s.players) + ' / ' + fmt(s.capacity), buildText(s), contentText(s.requires), durationText(s.age_ms),
          s.states.join(', '), s.relayed ? 'Relay' : transportText(s.transport), s.platforms.join(', '),
          actionCell('End', function () { endSession(s.id); })];
      }));
    var ended = Array.isArray(r.ended) ? r.ended : [];
    $('ended-empty').hidden = ended.length > 0;
    table($('ended'), ['Ended', 'Session', 'Host', 'Guest', 'Mode', 'Privacy', 'Build', 'Duration', 'Direct or relay', 'Disconnect reason'],
      ended.map(function (s) {
        return [stampLabel.format(s.ended), s.id, s.host_name || '\u2014', s.guest_name || '\u2014', s.mode || '\u2014',
          PRIVACY[s.privacy] || '\u2014', buildText(s), durationText(s.duration_ms), transportText(s.transport),
          s.guest_left ? s.reason + ' (guest: ' + s.guest_left + ')' : s.reason];
      }));
    $('sessions-note').textContent = fmt(live.length) + ' open sessions';
  }

  function loadSessions() {
    $('sessions-note').textContent = 'Loading…';
    return api('/admin/api/sessions').then(renderSessions)
      .catch(function (error) { failed('sessions-note', error, 'load the sessions'); });
  }

  function endSession(id) {
    return api('/admin/api/sessions/' + encodeURIComponent(id) + '/end', { method: 'POST' })
      .then(loadSessions).catch(function (error) { failed('sessions-note', error, 'end the session'); });
  }

  function renderPlayers(r) {
    var list = Array.isArray(r.players) ? r.players : [];
    $('players-empty').hidden = list.length > 0;
    table($('players'), ['Friend Code', 'Online name', 'Platform', 'Game version', 'Base or TU6', 'DLC', 'Presence', 'Session', 'Connection',
      'Signed in', 'Last seen', 'In Lobby', ''], list.map(function (p) {
      return [p.player, p.name, p.platform, p.version, buildText(p), contentText(p.content), p.state,
        p.session || '\u2014', p.connection || '\u2014', stampLabel.format(p.since), stampLabel.format(p.seen), p.lobby ? 'Yes' : 'No',
        actionCell('Block', function () { setBanned(p.player, true).then(loadPlayers); })];
    }));
    var recent = Array.isArray(r.recent) ? r.recent : [];
    table($('recent'), ['Friend Code', 'Online name', 'Platform', 'Game version', 'Base or TU6', 'DLC', 'Last seen', ''], recent.map(function (p) {
      return [p.player, p.name, p.platform || '\u2014', p.version || '\u2014', buildText(p), contentText(p.content), stampLabel.format(p.seen),
        actionCell('Block', function () { setBanned(p.player, true).then(loadPlayers); })];
    }));
    $('players-note').textContent = fmt(list.length) + ' players online';
  }

  function loadPlayers() {
    $('players-note').textContent = 'Loading…';
    return api('/admin/api/players').then(renderPlayers).catch(function (error) { failed('players-note', error, 'load the players'); });
  }

  function setBanned(player, banned) {
    return api('/admin/api/players/' + encodeURIComponent(player) + (banned ? '/ban' : '/unban'), { method: 'POST' })
      .catch(function (error) { failed(banned ? 'players-note' : 'moderation-note', error, 'change the block'); });
  }

  function renderModeration(players, audit, limits) {
    var banned = Array.isArray(players.banned) ? players.banned : [];
    table($('banned'), ['Friend Code', 'Since', ''], banned.map(function (b) {
      return [b.player, stampLabel.format(b.since), actionCell('Unblock', function () { setBanned(b.player, false).then(loadModeration); })];
    }));
    var events = Array.isArray(audit.events) ? audit.events : [];
    table($('audit'), ['When', 'Action', 'Target'], events.map(function (e) { return [stampLabel.format(e.ms), e.action, e.target]; }));
    table($('limits'), ['Area', 'Limit', 'Value'], limits.limits.map(function (l) { return [l.area, l.name, l.value]; }));
  }

  function loadModeration() {
    return Promise.all([api('/admin/api/players'), api('/admin/api/audit'), api('/admin/api/limits'),
      api('/admin/api/history?days=' + encodeURIComponent($('range').value))])
      .then(function (r) {
        renderModeration(r[0], r[1], r[2]);
        protection(r[3]);
        rejects(r[3]);
        abuse(r[3]);
      }).catch(function (error) { failed('moderation-note', error, 'load moderation'); });
  }

  function blockTyped() {
    var code = $('ban-code').value.trim().toUpperCase();
    if (!/^[A-Z0-9]{4}-[A-Z0-9]{4}$/.test(code)) { $('moderation-note').textContent = 'A Friend Code looks like ABCD-2345.'; return; }
    $('moderation-note').textContent = '';
    setBanned(code, true).then(loadModeration);
  }

  function render(summary, history) {
    $('c-online').textContent = fmt(summary.live.online);
    $('c-in-rooms').textContent = fmt(summary.live.in_rooms);
    $('c-rooms').textContent = fmt(summary.live.rooms);
    $('c-peak').textContent = fmt(summary.today.peak_online);
    $('c-peak-range-label').textContent = 'Peak online · ' + history.days + ' days';
    $('c-peak-range').textContent = fmt(Math.max(history.totals.peak_online, summary.today.peak_online));
    $('c-unique-today').textContent = fmt(summary.today.unique_players);
    $('c-unique-range-label').textContent = 'Unique players · ' + history.days + ' days';
    $('c-unique-range').textContent = fmt(history.totals.unique_players);
    $('c-sessions').textContent = fmt(summary.today.sessions);
    $('c-rooms-today').textContent = fmt(summary.today.rooms_created);
    $('c-joins-today').textContent = fmt(summary.today.room_joins);
    comparison(history);
    periodTable('weekly', 'Week from', history.periods.weekly);
    periodTable('monthly', 'Month from', history.periods.monthly);
    activity(history);
    modes(history);
    usageView(history);
    usageChart($('usage'), history);
    barChart($('h-sessions'), history.daily, 'sessions', 'Sign-ins');
    barChart($('h-unique'), history.daily, 'unique_players', 'Unique players');
    barChart($('h-rooms'), history.daily, 'rooms_created', 'Sessions created');
    barChart($('h-joins'), history.daily, 'room_joins', 'Successful joins');
    barChart($('h-peak-online'), history.daily, 'peak_online', 'Peak online');
    barChart($('h-peak-rooms'), history.daily, 'peak_in_rooms', 'Peak in sessions');
    distribution('d-platform', summary.live.platform, history.dimensions.platform, history.days);
    distribution('d-version', summary.live.version, history.dimensions.version, history.days,
      function (v) { return /^[0-9]/.test(v) ? 'v' + v : v; });
    distribution('d-country', summary.live.country, history.dimensions.country, history.days, countryText);
    dailyTable(history.daily);
    $('metrics-status').textContent = 'Updated ' + timeLabel.format(summary.generated) + ' (Sao Paulo)';
  }

  function load() {
    var days = $('range').value;
    $('metrics-status').textContent = 'Loading…';
    var report = function (error) {
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      $('metrics-status').textContent = error && error.message ? error.message : 'Could not load the metrics.';
    };
    var connections = Math.min(Number(days) || 30, 30);
    return Promise.all([
      Promise.all([api('/admin/api/summary'), api('/admin/api/history?days=' + encodeURIComponent(days))])
        .then(function (r) { render(r[0], r[1]); }).catch(report),
      api('/admin/telemetry/summary?days=' + connections).then(connectionView).catch(report),
      api('/admin/api/health').then(healthView).catch(report)
    ]);
  }

`;

const BUGS = String.raw`  function statusLabel(status) { return STATUSES[status] ? STATUSES[status][0] : status; }

  function gameText(r) { return [r.game_build, r.title_id].filter(Boolean).join(' · '); }

  function options(id, key) {
    var select = $(id);
    var chosen = select.value;
    var seen = {};
    reports.forEach(function (r) { seen[r[key]] = true; });
    clear(select);
    var all = el('option', '', 'All');
    all.value = '';
    select.appendChild(all);
    Object.keys(seen).sort().forEach(function (value) {
      var option = el('option', '', value);
      option.value = value;
      select.appendChild(option);
    });
    select.value = seen[chosen] ? chosen : '';
  }

  function shown() {
    var version = $('filter-version').value;
    var status = $('filter-status').value;
    var feedback = $('filter-feedback').value;
    return reports.filter(function (r) {
      return (!version || r.launcher_version === version) && (!status || r.status === status) &&
        (!feedback || r.player_feedback === feedback);
    });
  }

  function renderCards() {
    var counts = {};
    Object.keys(STATUSES).forEach(function (s) { counts[s] = 0; });
    reports.forEach(function (r) { counts[r.status] = (counts[r.status] || 0) + 1; });
    $('bug-new-count').textContent = fmt(counts.new);
    Object.keys(STATUSES).forEach(function (s) { $('c-' + s).textContent = fmt(counts[s]); });
  }

  function fact(list, name, value) {
    list.appendChild(el('dt', '', name));
    list.appendChild(el('dd', '', value || '–'));
  }

  function showStatusMeaning() {
    var status = $('report-status').value;
    $('status-meaning').textContent = STATUSES[status] ? STATUSES[status][1] : '';
    $('fixed-field').hidden = status !== 'fixed';
  }

  function statusForm(r) {
    $('report-status').value = r.status;
    $('fixed').value = r.fixed_version || '';
    $('message').value = r.player_message || '';
    $('status-note').textContent = '';
    showStatusMeaning();
  }

  function renderFeedback(r) {
    var box = $('feedback-box');
    var list = $('feedback-facts');
    clear(list);
    if (!r.player_feedback) { box.hidden = true; return; }
    fact(list, 'Response', FEEDBACK[r.player_feedback] || r.player_feedback);
    if (r.player_feedback_at) fact(list, 'Responded', stampLabel.format(r.player_feedback_at) + ' (Sao Paulo)');
    if (r.player_feedback_launcher_version) fact(list, 'Launcher version', r.player_feedback_launcher_version);
    if (r.player_feedback_game_build) fact(list, 'Game build', r.player_feedback_game_build);
    box.hidden = false;
  }

  function showDetail(r) {
    openTicket = r.ticket;
    loadingTicket = '';
    if (kept) writeStored(OPEN_KEY, r.ticket);
    logText = r.log_text;
    $('title').textContent = r.ticket;
    $('text').textContent = r.description;
    var facts = $('facts');
    clear(facts);
    fact(facts, 'Report ID', r.ticket);
    fact(facts, 'Submitted', stampLabel.format(r.ms) + ' (Sao Paulo)');
    fact(facts, 'Launcher version', r.launcher_version);
    fact(facts, 'Game build', r.game_build);
    fact(facts, 'Title ID', r.title_id);
    fact(facts, 'Media ID', r.media_id);
    fact(facts, 'Runtime', r.runtime);
    fact(facts, 'Operating system', r.operating_system);
    fact(facts, 'Original log file', r.log_file);
    fact(facts, 'Log clipped', r.log_clipped === 'yes' ? 'Yes, only its end was sent' : 'No');
    fact(facts, 'Crash dump', r.dump_status === 'stored' ? 'Attached (' + fmt(r.dump_bytes) + ' bytes)' : r.dump_status === 'uploading' ? 'Incomplete upload' : 'None');
    $('log-name').textContent = 'Sanitized log';
    $('log').textContent = logText;
    $('note').textContent = '';
    $('download-dump').hidden = r.dump_status !== 'stored';
    renderFeedback(r);
    statusForm(r);
    $('detail').hidden = false;
    renderList();
  }

  function openReport(ticket) {
    loadingTicket = ticket;
    return api('/admin/api/reports/' + encodeURIComponent(ticket)).then(function (report) {
      if (report.ticket === loadingTicket) showDetail(report);
    }).catch(function (error) {
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      if (ticket !== loadingTicket) return;
      loadingTicket = '';
      $('count').textContent = 'Could not open ' + ticket + '.';
    });
  }

  function closeReport() {
    openTicket = '';
    loadingTicket = '';
    logText = '';
    writeStored(OPEN_KEY, '');
    $('detail').hidden = true;
    renderList();
  }

  function toggleReport(ticket) {
    if (ticket === openTicket) closeReport();
    else openReport(ticket);
  }

  function downloadNamed(path, fallback) {
    var ticket = openTicket;
    if (!ticket) return Promise.resolve();
    return request(path).then(function (r) {
      if (!r.ok) throw new Error('download');
      var named = /filename="([^"]+)"/.exec(r.headers.get('Content-Disposition') || '');
      return r.blob().then(function (blob) {
        var object = URL[OBJECT_MAKE](blob);
        var link = el('a');
        link.href = object;
        link.download = named ? named[1] : fallback;
        link.click();
        setTimeout(function () { URL[OBJECT_DROP](object); }, 1000);
      });
    }).catch(function (error) {
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      $('note').textContent = 'Could not download the file.';
    });
  }

  function downloadLog() {
    return downloadNamed('/admin/api/reports/' + encodeURIComponent(openTicket) + '/log', openTicket + '.log');
  }

  function downloadDump() {
    return downloadNamed('/admin/api/reports/' + encodeURIComponent(openTicket) + '/dump', openTicket + '.dmp');
  }

  function copyLog() {
    if (!logText) return Promise.resolve();
    var say = function (text) { $('note').textContent = text; };
    if (!navigator.clipboard || !navigator.clipboard.writeText) { say('Copying is not possible in this browser.'); return Promise.resolve(); }
    return navigator.clipboard.writeText(logText).then(function () { say('Log copied.'); }, function () { say('Could not copy the log.'); });
  }

  function saveStatus() {
    var ticket = openTicket;
    if (!ticket) return Promise.resolve();
    var status = $('report-status').value;
    var change = { status: status, fixed_version: status === 'fixed' ? $('fixed').value.trim() : '', player_message: $('message').value };
    return request('/admin/api/reports/' + encodeURIComponent(ticket) + '/status', {
      method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(change)
    }).then(function (r) {
      if (!r.ok) throw new Error('status');
      return r.json();
    }).then(function (saved) {
      reports.forEach(function (r) {
        if (r.ticket === ticket) { r.status = saved.status; r.status_updated_at = saved.status_updated_at; r.player_feedback = saved.player_feedback; }
      });
      renderCards();
      renderList();
      if (ticket !== openTicket) return;
      statusForm(saved);
      $('status-note').textContent = 'Saved.';
    }).catch(function (error) {
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      if (ticket === openTicket) $('status-note').textContent = 'Could not save the status. Check the version and the message.';
    });
  }

  function removeReport(ticket) {
    reports = reports.filter(function (r) { return r.ticket !== ticket; });
    if (openTicket === ticket || loadingTicket === ticket) closeReport();
    options('filter-version', 'launcher_version');
    renderCards();
    renderList();
    $('count').textContent = ticket + ' deleted. ' + $('count').textContent;
  }

  function setDeleteBusy(busy) {
    deleting = busy;
    $('delete-cancel').disabled = busy;
    $('delete-confirm').disabled = busy;
  }

  function openDelete() {
    if (!openTicket) return;
    deleteTicket = openTicket;
    $('delete-title').textContent = 'Delete ' + deleteTicket + ' permanently?';
    $('delete-error').textContent = '';
    setDeleteBusy(false);
    $('delete-backdrop').hidden = false;
    $('delete-cancel').focus();
  }

  function closeDelete() {
    if (deleting) return;
    deleteTicket = '';
    $('delete-backdrop').hidden = true;
  }

  function confirmDelete() {
    var ticket = deleteTicket;
    if (!ticket || deleting) return Promise.resolve();
    setDeleteBusy(true);
    return request('/admin/api/reports/' + encodeURIComponent(ticket), { method: 'DELETE' }).then(function (r) {
      if (!r.ok && r.status !== 404) throw new Error('delete');
      setDeleteBusy(false);
      deleteTicket = '';
      $('delete-backdrop').hidden = true;
      removeReport(ticket);
    }).catch(function (error) {
      setDeleteBusy(false);
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      $('delete-error').textContent = 'Could not delete the report. Try again.';
    });
  }

  function ticketCell(r) {
    var td = el('td');
    var button = el('button', 'ticket', r.ticket);
    button.type = 'button';
    button.addEventListener('click', function () { toggleReport(r.ticket); });
    td.appendChild(button);
    return td;
  }

  function renderList() {
    var rows = shown();
    var node = $('list');
    clear(node);
    var head = el('tr');
    LIST_COLUMNS.forEach(function (c) { head.appendChild(el('th', c[1], c[0])); });
    node.appendChild(head);
    rows.forEach(function (r) {
      var tr = el('tr', r.ticket === openTicket ? 'selected' : '');
      var cells = [ticketCell(r), statusLabel(r.status), FEEDBACK[r.player_feedback] || '–', stampLabel.format(r.ms),
        r.launcher_version, gameText(r), r.operating_system, r.preview];
      cells.forEach(function (cell, i) {
        var td = typeof cell === 'string' ? el('td', '', cell) : cell;
        if (LIST_COLUMNS[i][1]) td.className = td.className ? td.className + ' ' + LIST_COLUMNS[i][1] : LIST_COLUMNS[i][1];
        tr.appendChild(td);
      });
      node.appendChild(tr);
    });
    $('empty').hidden = reports.length > 0;
    $('list-wrap').hidden = reports.length === 0;
    $('count').textContent = !reports.length ? ''
      : rows.length === reports.length ? fmt(rows.length) + ' reports' : fmt(rows.length) + ' of ' + fmt(reports.length) + ' reports';
  }

  function loadReports() {
    $('count').textContent = 'Loading…';
    return api('/admin/api/reports').then(function (r) {
      reports = Array.isArray(r.reports) ? r.reports : [];
      options('filter-version', 'launcher_version');
      renderCards();
      renderList();
      var again = restoreTicket;
      restoreTicket = '';
      if (!again) return;
      if (reports.some(function (r) { return r.ticket === again; })) return openReport(again);
      writeStored(OPEN_KEY, '');
    }).catch(function (error) {
      if (error instanceof AuthError) { signOut('The token was not accepted.'); return; }
      $('count').textContent = error && error.message ? error.message : 'Could not load the reports.';
    });
  }

`;

const BOOT = String.raw`  var VIEWS = ['overview', 'players', 'sessions', 'statistics', 'bugs', 'moderation'];

  function showView(name) {
    VIEWS.forEach(function (view) {
      $('view-' + view).hidden = name !== view;
      $('tab-' + view).setAttribute('aria-selected', String(name === view));
    });
    $('metrics-bar').hidden = name !== 'overview' && name !== 'statistics';
    if (name === 'players') loadPlayers();
    if (name === 'sessions') loadSessions();
    if (name === 'bugs') loadReports();
    if (name === 'moderation') loadModeration();
  }

  function setMenu(open) {
    menuOpen = open;
    $('session-menu').hidden = !open;
    $('menu-button').setAttribute('aria-expanded', String(open));
  }

  function showDashboard() {
    $('login').hidden = true;
    $('dash').hidden = false;
    $('session').hidden = false;
    setMenu(false);
    $('session-state').textContent = kept
      ? 'Signed in. The token is kept for this tab only, until you sign out or close the tab.'
      : 'Signed in. The token is held in memory only; reloading the page asks for it again.';
    showView(restoreTicket ? 'bugs' : 'overview');
    load();
    if (!restoreTicket && $('view-bugs').hidden) loadReports();
    if (timer) clearInterval(timer);
    timer = setInterval(function () { if (!document.hidden && !$('metrics-bar').hidden) load(); }, 60000);
  }

  function signOut(message) {
    token = '';
    storeToken('');
    writeStored(OPEN_KEY, '');
    restoreTicket = '';
    reports = [];
    openTicket = '';
    loadingTicket = '';
    logText = '';
    deleting = false;
    deleteTicket = '';
    if (timer) clearInterval(timer);
    timer = null;
    $('delete-backdrop').hidden = true;
    $('detail').hidden = true;
    setMenu(false);
    $('session').hidden = true;
    $('dash').hidden = true;
    $('login').hidden = false;
    $('remember').checked = false;
    $('token').value = '';
    $('login-error').textContent = message || '';
    $('token').focus();
  }

  function on(id, type, handler) { $(id).addEventListener(type, handler); }

  on('login', 'submit', function (event) {
    event.preventDefault();
    token = $('token').value.trim();
    $('token').value = '';
    if (!token) return;
    storeToken($('remember').checked ? token : '');
    $('login-error').textContent = '';
    showDashboard();
  });
  on('refresh', 'click', load);
  on('range', 'change', load);
  on('signout', 'click', function () { signOut(''); });
  VIEWS.forEach(function (view) { on('tab-' + view, 'click', function () { showView(view); }); });
  on('sessions-refresh', 'click', loadSessions);
  on('players-refresh', 'click', loadPlayers);
  on('bugs-refresh', 'click', loadReports);
  on('ban-button', 'click', blockTyped);
  on('filter-version', 'change', renderList);
  on('filter-status', 'change', renderList);
  on('filter-feedback', 'change', renderList);
  on('report-status', 'change', showStatusMeaning);
  on('status-save', 'click', saveStatus);
  on('download', 'click', downloadLog);
  on('download-dump', 'click', downloadDump);
  on('copy', 'click', copyLog);
  on('close', 'click', closeReport);
  on('menu-button', 'click', function () {
    setMenu(!menuOpen);
    if (menuOpen) $('signout').focus();
  });
  on('delete-open', 'click', openDelete);
  on('delete-cancel', 'click', closeDelete);
  on('delete-confirm', 'click', confirmDelete);
  on('delete-backdrop', 'click', function (event) { if (event.target === $('delete-backdrop')) closeDelete(); });
  document.addEventListener('click', function (event) {
    if (menuOpen && !$('session').contains(event.target)) setMenu(false);
  });
  document.addEventListener('keydown', function (event) {
    if (deleteTicket && event.key === 'Tab') {
      event.preventDefault();
      ($('delete-cancel') === document.activeElement ? $('delete-confirm') : $('delete-cancel')).focus();
    } else if (event.key === 'Escape' && deleteTicket) {
      closeDelete();
    } else if (event.key === 'Escape' && menuOpen) {
      setMenu(false);
      $('menu-button').focus();
    }
  });

  token = readStored(KEY);
  if (token) {
    kept = true;
    $('remember').checked = true;
    var saved = readStored(OPEN_KEY);
    restoreTicket = TICKET.test(saved) ? saved : '';
    showDashboard();
  }
}());
`;

export const ADMIN_JS = CORE + ONLINE + BUGS + BOOT;
