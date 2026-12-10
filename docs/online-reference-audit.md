# Online multiplayer: reference audit

Which code the online port reuses, from which repository and revision, and which requested reference commits were
used or were not available. Similarity is the share of equal non-blank lines between our file and the reference file
(Python `difflib`, measured on 2026-12-07). None of the reference repositories was changed.

## Repositories and revisions

| Repository | Revision read | Role |
| --- | --- | --- |
| tmnt-turtles-in-time-reshelled-recompiled | `3432726` (release: prepare TMNT v0.2.0); its online code is identical at HEAD `337eefc` | primary source: Worker, client service, transport, launcher Online page |
| el-chavo-kart-recompiled | HEAD `853907d` | compared; the same lineage as TMNT, older |
| ssf2t-hd-remix-recompiled | HEAD `b6f5bf6` | compared; the lineage's origin; rollback not used |
| alienation-pc | HEAD `e0f6d90` | model for one Worker with reports inside, the tabbed dashboard and `tools/worker.ps1`; no code copied |
| dragons-crown-pro-pc | HEAD `4c4915a` | same model as Alienation; Connection test verdicts, carried by TMNT; PS4 Matching2/NP not used |
| ReXGlue SDK | v0.13.0 (`c6a2915b67f2`, the project's pinned SDK) | XAM and NetDll stubs audited; no SDK patch added |

King Kong `14edad85`: **not available locally** (no King Kong repository on this machine); nothing from it is used.

## Requested commits

"Reused" means our file descends from the TMNT export, which contains the commit. The similarity shown is against
that commit's own version of the file.

| Commit | Subject | Result |
| --- | --- | --- |
| TMNT `92e43e5e` | enable working online multiplayer matches | reused: Worker directory/room/protocol/beacon, local server (0.84-1.00), client service |
| TMNT `74323a52` | stabilize online multiplayer gameplay | reused: room, relay, `lobby_mux`, `online_game_socket` (0.96-1.00), reason codes |
| TMNT `309f25bb` | harden online lobby against abuse and quota exhaustion | reused: `abuse.js`, `edge.js`, worker limits, abuse/protection tests (0.87-1.00) |
| TMNT `0904887b` | harden multiplayer protections, clean up online launcher | reused: quota/protection-path tests (1.00), `admin_page.js` (0.86); its launcher changes adapted in `online_page.cpp` (0.51) |
| TMNT `12f0555f` | online metrics dashboard | reused: `metrics.js` (0.85), `telemetry.js` (0.99), `admin.js`, dashboard tests; the audio part does not apply |
| El Chavo `3785fb7e` | add online multiplayer infrastructure | same lineage, superseded by the TMNT versions (0.43-0.59 against ours); `local/host.js`, `local/ws.js` equal |
| El Chavo `c379ae18` | complete online multiplayer flow, stabilize local testing | superseded: rendezvous and connection test come from TMNT (0.58-0.75 against this commit) |
| El Chavo `65f79517` | harden release runtime and online stability | `friend_code_field.h` (0.93) and `upnp.cpp` (0.97) match; taken through TMNT |
| El Chavo `4ed3c0b5` | redesign online gameplay metrics dashboard | superseded by TMNT's dashboard (0.44-0.54) |
| SSF2T `1ec543ca` | rollback netplay foundation | only `udp_transport` survives (0.81-0.84, through TMNT); rollback not used |
| SSF2T `d5e89201` | online rollback netplay, direct UDP and relay | lineage of the Worker and transport (0.41-1.00 through TMNT); rollback not used |
| SSF2T `cdcdad02` | harden online lobby against abuse | superseded by TMNT `309f25bb` (same subject; 0.42-0.70) |
| SSF2T `f7507fb7`, `5a4b3f03` | fight telemetry and match analytics | fight-specific; only the wire/protocol shape survives (0.45-0.67); no fight analytics |
| SSF2T `dd2b93eb` | Worker admin metrics dashboard | superseded by TMNT's dashboard (0.42-0.56) |

Online play, telemetry, bug reports and the one dashboard now share the Worker `server/crackdown`, merged from this
project's own lobby and bug report services. The similarity figures below were measured before that merge.

## Files by origin

**From TMNT, renamed for Crackdown (similarity to TMNT HEAD):**

- Online part of the Worker `server/crackdown`: `local/host.js`, `local/rooms.js`, `local/ws.js`, `src/beacon.js`, `src/sha256.js` (1.00);
  `src/telemetry.js` (0.99), `src/reasons.js` (0.96), `src/room.js` (0.95), `src/edge.js` (0.95), `src/abuse.js` (0.94),
  `src/worker.js` (0.90), `src/metrics.js` (0.87), `src/hub.js` (0.84), `local/server.js` (0.84), `src/protocol.js`
  (0.79), `src/admin_page.js` (0.77), `src/admin.js` (0.71); tests 0.89-1.00 (`dashboard.test.js` 0.69).
- Client service `src/online`: `match_session`, `telemetry.cpp` (1.00); `rendezvous`, `connection_test`,
  `websocket_posix`, `lobby_link`, `friend_view`, `peer_ping` (0.97-0.99); `identity`, `upnp`, `websocket_win`,
  `instance`, `establishment`, `local_addresses`, `random` (0.94-0.97); `net_addr`, `stun`, `online_service` (0.91-0.92);
  `protocol` (0.85), `websocket_frame` (0.77).
- Transport `src/netplay`: `lobby_mux`, `online_game_socket`, `udp_transport`, `relay_frame` (0.95-0.99).
- Launcher and tools: `online_tabs.h` (0.97), `clipboard_win32` (0.94-0.98), `friend_code_field` (0.91-0.97),
  `connection_test_gate.h` (0.98), `search_ticket.h` (0.93), `online_page` (0.82-0.88), `online_layout.h` (0.85),
  `clipboard_sdl.cpp` (0.91), `assets/launcher/icons/online.svg` (identical; CC0, listed in SOURCES.md).
- Partly: `online_runtime` (0.65-0.70), `socket_select.h` (0.63), `player_match_net` (0.49-0.60), `player_match`
  (0.34-0.45), `online_bridge.cpp` (0.31).

**Written for Crackdown** (no counterpart): `src/netplay/guest_sockets.*` and `src/netplay/reliable_stream.*` (the
game needs a TCP-like stream plus VDP datagrams, while TMNT only needed datagrams), `src/online_live_hooks.cpp`,
`src/online_net_hooks.cpp`, `src/online_content.h`, `src/title_storage.*` (no reference repository implements Xbox LIVE
title storage), `online_title_storage_tests`, `online_live_calls_tests`, the guest execution harness (`tests/guest/`,
`startup_guest_tests.cpp`, `coop_guest_tests.cpp`), `src/socket_trace.h`, `src/live_calls.*` (TMNT's `live_fix.cpp` hooks the friends enumerator too, but only ever
answers an empty list; no code was copied), `src/be_bytes.h`, `src/invite_ui.*` (the Guide replacement),
`src/ping_overlay.*`, `src/online_log.*`, `src/online_pt_br_text.h`, the Crackdown hooks and address-map rows, tests
`netplay_guest_sockets_tests`, `online_player_match_tests`, `online_log_tests`, the Worker tests `capacity`,
`config`, `public_sessions`, `resource_limits`, `storage_migration`, and the scripts `tools/online-instance.ps1`,
`tests/online_*.ps1`, `tests/online_*.sh`, `tests/online_websocket_tls_front.js`, `tests/worker_tests.ps1`.

## SDK facts relied on (ReXGlue v0.13.0)

- `NetDll_WSAEventSelect`, `XNetConnect`, `XNetGetConnectStatus`, `XNetCreateKey`, `XNetRegisterKey`,
  `XNetUnregisterKey`, `XNetQosLookup` and `XNetServerToInAddr` are export stubs that leave r3 unset, so the title's
  wrappers are hooked instead of relying on them.
- The XGI session messages answer success and write nothing (no session info, nonce or results). The session wrappers
  are hooked, as TMNT did.
- XLIVEBASE `0x00058035` (XStorageBuildServerPath) is not implemented and fails, and the title's storage transfers go
  through an online task library the runtime has no handler for, so the title's storage calls are hooked.
- `XamUserGetSigninState` always answers "signed in locally", so `XContentGetMarketplaceCounts` refuses a LIVE player,
  and XLIVEBASE `0x00058020` (the friends enumerator) is not implemented.
- XLIVEBASE `0x00050002` (XInviteSend) is not implemented: the request completes with an error and the title's
  argument block from `XamAlloc` is never freed.
- `NetDll_WSAWaitForMultipleEvents` passed "wait all" to the kernel as its wait type, where 0 means all (patch 0183).
- No reference repository hooks XInviteSend or `XamShowGamerCardUIForXUID`, or publishes session contexts and
  properties to search results, so those are written for Crackdown on the existing invite, Guide and session code.
- `XamContentCreateEx` uses the SDK profile XUID and ignores the title-visible one, so the synthetic online XUID cannot
  move saves.

## Not cross-checked

The El Chavo and SSF2T commits were compared file by file with the measure above. Their unique game-specific parts
(kart and fight gameplay, rollback, fight analytics) were not read in full, because Crackdown runs its own netcode and
uses none of them.
