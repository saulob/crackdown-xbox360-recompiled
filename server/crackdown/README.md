# crackdown

The one Cloudflare Worker of the Crackdown recompiled PC port. It serves online play (identity, friends, presence,
sessions, parties of two, invites, a relay for players who cannot reach each other directly, telemetry), the
launcher's bug reports with crash dumps and developer replies, and one private dashboard. Game traffic goes directly
between the PCs over UDP whenever it can.

| | |
| --- | --- |
| Online play | `wss://crackdown.saulobenigno.workers.dev` |
| Bug reports | `https://crackdown.saulobenigno.workers.dev/v1/reports` |
| Dashboard | `https://crackdown.saulobenigno.workers.dev/admin` |
| Health | `https://crackdown.saulobenigno.workers.dev/health` |

The online protocol is in [PROTOCOL.md](PROTOCOL.md), the report workflow in
[docs/bug-reports.md](../../docs/bug-reports.md).

**Status: checked locally only. Nothing is deployed until you run the deploy steps below yourself.**

## Layout

- `src/worker.js`: the router and three SQLite-backed Durable Objects. `CrackdownLobby` (binding `LOBBY`, one object)
  is the directory, reached by a WebSocket to `/`. `CrackdownMatch` (binding `MATCH`, one object per party) is a match
  room at `/match/<16 hex>`. `BugReportDesk` (binding `REPORTS`, one object) holds the bug reports. WebSockets use the
  Hibernation API.
- Online play: `hub.js` (directory), `room.js` (match room and relay), `protocol.js`, `reasons.js` with
  `reason-codes.txt` (shared with the client), `abuse.js`, `edge.js`, `telemetry.js`, `metrics.js`, `beacon.js`.
- Bug reports: `report_api.js` (HTTP routes), `report_service.js`, `reports.js` (storage), `report_limits.js`.
- Dashboard: `admin.js` (routes and sign-in), `admin_page.js` (the page).
- `local/` and `test/`: a Node stand-in (`node:http`, `node:sqlite`) used only by the automated tests.

## Storage

Reports and online data live in separate Durable Objects and never share a table. This Worker starts with empty
storage: nothing is copied from an earlier Worker. Schema changes are additive, and an online database written by a
newer Worker is refused untouched. Players, friendships and bans survive restarts; parties, invites and
advertised sessions live only while their players are connected (plus a 30 s grace).

## Security and privacy

- A player is a private 64-hex token that never leaves their PC; the directory stores only its hash. The friend code is
  derived from it.
- Public listings never carry a friend code, account, token, address, endpoint, match id or QoS data. A peer's address
  is shared only with members of the same party.
- A bug report is read back only with its private receipt, of which only a salted hash is stored. Crash dumps are
  downloadable only through the dashboard.
- Quotas per account and per address, message rate buckets per socket, and two Cloudflare rate limits:
  `WS_UPGRADE_LIMITER` (30 upgrades per 60 s) and `REPORT_LIMITER` (20 report requests per 60 s). Their
  `namespace_id` values are numbers chosen in `wrangler.toml`; nothing has to be created for them.
- The dashboard has one secret, `CRACKDOWN_ADMIN_TOKEN` (24 characters or more). Every data route needs
  `Authorization: Bearer <token>`, refuses other origins and limits failed sign-ins. Without the secret those routes
  answer 503; the empty page itself still loads. Moderation actions are written to an audit trail.

## Dashboard

- **Overview:** players online, active sessions, unique players, peaks, direct or relay, connection results, health.
- **Players:** recent identities. **Sessions:** live and ended sessions with host, guest, mode, privacy, duration,
  connection state and disconnect reason.
- **Statistics:** daily, weekly and monthly activity, platforms, builds, modes, relay traffic and service usage.
- **Bugs:** reports, status, replies to the player, test requests, log and dump downloads, deletion.
- **Moderation:** blocking identities, ending sessions, abuse counters, limits in force, audit trail.

Every number is recorded data; nothing is estimated. Statistics start empty on a new deployment.

## Tests

Headless, in-process and loopback only. Node.js 22.13 or later; no `npm install` is needed. From the repository root:

```powershell
.\tools\test.ps1 -Online
.\tools\test.ps1 -Group worker
```

## Deploy (manual)

Run these yourself, from the repository root, in PowerShell 7. Wrangler must be installed; `wrangler login` opens a
browser for your Cloudflare account.

1. Check the bundle (uploads nothing):

   ```powershell
   .\tools\worker.ps1 -DryRun
   ```

2. Deploy:

   ```powershell
   wrangler login
   .\tools\worker.ps1
   ```

3. Set the dashboard secret. Generate a value, keep it in your password manager and paste it at the prompt:

   ```powershell
   [Convert]::ToBase64String([Security.Cryptography.RandomNumberGenerator]::GetBytes(32))
   cd server\crackdown
   wrangler secret put CRACKDOWN_ADMIN_TOKEN
   cd ..\..
   ```

4. Check health and open the dashboard:

   ```powershell
   Invoke-RestMethod https://crackdown.saulobenigno.workers.dev/health
   Start-Process https://crackdown.saulobenigno.workers.dev/admin
   ```

   Health answers `service` `crackdown` and `status` `ok`. The dashboard's Overview shows whether both stores and both
   rate limits are working.

## Retiring the old Worker (manual)

The earlier bug report Worker, `crackdown-bug-reports`, is not used by this port version. Delete it only after you have
verified the new Worker and saved any report, log or dump you want to keep from the old dashboard.

**Deleting the old Worker destroys its Durable Object storage too: its historical reports, logs and crash dumps may be
lost permanently.** Players on older releases that still point at it can no longer send or read reports.

```powershell
wrangler delete crackdown-bug-reports --dry-run
wrangler delete crackdown-bug-reports
```

Run both from the repository root and check the name Wrangler asks you to confirm. A `crackdown-lobby` Worker was never
deployed, so there is nothing to delete for it.

A report sent to the old Worker stays listed under **My reports** on the player's PC, but the new service does not know
it and cannot show its status.
