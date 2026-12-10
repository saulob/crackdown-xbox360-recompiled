# crackdown online protocol 1

The contract between the game client (`src/online`, `src/netplay`) and the Worker (`server/crackdown`). It is the TMNT
Re-Shelled lobby protocol (TMNT export `3432726`, `server/tmnt-lobby`, protocol 4) with the changes listed under
"Changes from TMNT". Every message not listed there keeps the TMNT name, fields and answer.

## Identity

| | value |
|---|---|
| service (`/health`, `capabilities`) | `crackdown` |
| `game` in `hello` and telemetry `ctx` | `crackdown-recompiled-pc` |
| `proto` | `1` |
| `guest` | `base` or `tu6` |
| `build` | 0 to 65535 |
| `content` | u32 DLC mask; bit 0 Free-For-All, bit 1 Four-Play, bit 2 Getting Busy, bit 3 Keys to the City; other bits are dropped |
| party size | 2 (`capabilities.max_party`) |
| friend code | `XXXX-XXXX` from `sha256("crackdown-player-id:" + token)` (TMNT: `tmnt-player-id:`) |
| stored hashes | `sha256("crackdown-token:" + token)`, `sha256("crackdown-join:" + join_token)` |
| default URL | `wss://crackdown.saulobenigno.workers.dev/`; rooms at `/match/<16 hex>` |
| client User-Agent | `CrackdownPC` |

One JSON object per text frame; the literal `ping` is answered `pong`. Requests `{"op", "seq", ...}`, answers
`{"re", "code", ...}`, events `{"ev", ...}`. Binary frames on room sockets are relay frames.

## Compatibility rules

- `hello` is checked in this order: `game` (`other_game`), `proto` (`proto`), `guest` (`bad_guest`), then `build`,
  `content`, `token` (`bad_request`) and the player id (`unauthorized`). A banned identity is answered `banned`.
- Two players can play together only with the same `guest` and `build` (`version_mismatch`).
- A session declares `requires` (required in `pm.host`, an integer 0 to 15), which must equal the host's `content`
  from `hello`. A player whose `content` differs is refused: `content_missing` when the player lacks a pack the session
  has, `content_mismatch` when the player has a pack the session lacks, `getting_busy_mismatch` when only Getting Busy
  differs. A host that sends another `requires` is refused `bad_request`. The same check runs for `pm.join`,
  `invite.send` and `invite.accept`.

## Changes from TMNT

| message | change |
|---|---|
| `hello` (request) | `proto` 1; `game` `crackdown-recompiled-pc`; `guest` `base`/`tu6`; new optional `content` (u32, default 0) |
| `hello` (errors) | `bad_game` renamed `other_game`; new `banned` |
| `hello` (answer) | `capabilities` drops `bug_reports`, `snes_features`, `snes_modes`; adds `public_sessions: true`, `content_mask: 15`; `max_party` is 2 |
| `pm.host` | new optional `privacy` (`public`, `friends` default, `private`), `mode` (`[a-z0-9_]{1,24}`, default `campaign`), `requires` (0 to 15, default 0); `slots` 2 only; new error `content_missing` |
| `pm.host`, `pm.search` | optional `attributes`: the game's session contexts and properties as lower-case hex, at most 384 bytes; returned with each row, public sessions of strangers included |
| `pm.search` | rows add `privacy`, `mode`, `requires`; a player in no party also gets compatible public sessions after friends' ones, with `player: ""`, `qos: ""` and the display name; `private` sessions are never listed |
| `pm.join` | from outside a party also joins a `public` session (not only a friend's `friends` one); new error `content_missing` |
| `invite.send`, `invite.accept` | new error `content_missing` when the advertised session requires content the invitee lacks |
| `lobby.sessions` | **new** (see below) |
| `invite.send`, `invite.accept` | both need a game connection (`presence.game` `open: true`); an invite to a friend whose game is not running is refused `not_in_game` (the friend stays `online`), and the `invite` event goes only to the player's game connections |
| friend rows (`friends.list`, `friend.status`, `friend.added`) | new `game_open` (boolean): the friend has a running game, not only a launcher |
| friend rows (`friend.status`) | also sent when a connection of an online player greets with another `guest`, `build`, `platform`, `version` or game state, or closes while another connection of the player remains with a different look; a player is described by the newest greeted connection, so a reconnect on another build is not shadowed by the old connection |
| `hello` (answer) | `capabilities.game_presence: true`; a client that does not see it sends no `presence.game` and treats every friend as in game |
| reason codes | new `not_in_game` (service), `game_closed` (invite) |
| `party.report` | **removed** (turtle party snapshots) |
| `incident.file`, `incident.status`, `incident.read` | **removed** (bug reports use the HTTP routes `/v1/reports…` of the same Worker, in storage of their own) |
| `match.hello` | no `snes` field in the request or the answer |
| `snes.update`, `snes.lock`, event `match.snes` | **removed** |
| telemetry event `party_reached_4` | renamed `party_reached_full` (summary counter `parties_reached_full`) |
| socket close `4003` `banned` | **new**: an admin ban closes the player's open sockets |
| reason codes | `bad_game` → `other_game`; new `content_missing`, `banned`; `snes_mismatch` removed (`reason-codes.txt`) |

## New directory ops

| op | fields | answer |
|---|---|---|
| `presence.game` | `open` (boolean) | `{open}`: the connection is a running game (`true`) or only a launcher (`false`, the state after `hello`); needs presence. Friends hear `friend.status` when it changes. Ending it with `open: false` ends the invitations the player holds with `game_closed` unless another game connection of the same player remains |
| `lobby.sessions` | | `sessions[]`: up to 50 non-private, live sessions of the same `guest` and `build` the player may join, friends' first, then joinable, then newest; needs presence; limited with `pm.search` (6 burst, then 1/s) |

A `lobby.sessions` row: `{session, name, mode, privacy, players, capacity, guest, build, requires, content, joinable,
friend, age_ms, transport}`. `content` is the reason code the viewer would be refused with (`""` when compatible),
`joinable` is `players < capacity && content == ""`, `transport` is `relay` once the party relayed traffic, else `""`. A row never carries an account, friend
code, token, address, endpoint, match id or QoS data; join with `pm.join {session}`.

Privacy: `public` is listed to every compatible player and joinable without an invite; `friends` is visible only to the
host's friends (`pm.search`, `lobby.sessions`, `pm.join`); `private` is reached only through `invite.send`.

## Unchanged

Everything else is TMNT protocol 4 as is: `ping`, `friends.list`, `friends.requests`, `friends.accept`, `.decline`,
`.remove`, `lobby.publish`, `party.create`, `party.leave`, `party.kick`, `invite.decline`, `pm.cancel`,
`telemetry.batch`; the room ops `match.endpoint`, `match.transport`, `match.link`, `match.leave`, `ping`; every event
(`friend.*`, `invite`, `invite.ended`, `party.update`, `party.ended`, `match.*`, `relay.closed`); the party snapshot, the
grace and resume rules (30 s seat grace, generations, close `4001` for a replaced socket); heartbeats; relay frames
(`"SR"`, version 2, type 1, 16-byte header, 1 to 1472 bytes payload, same validation and budgets) and the limits.
Room slots are 1 to 4 in the room engine and on the wire; the directory never seats more than `max_party`.
