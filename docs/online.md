# Online multiplayer

Crackdown's own online co-op runs again: the game's menus host, find and join sessions, and the game's own network
code carries the match. The port only replaces the services Xbox LIVE provided (identity, sessions, invites, addresses)
and moves the game's bytes between the two PCs. Nothing about gameplay is replicated, predicted or rolled back by the
port, and Microsoft's services are never contacted.

**Status:** tested headlessly only (see [Commands](#commands)). Playing a match has not been validated: it needs the
Worker deployed and a manual test on two PCs or two instances.

## What the original game offers

Read from the Base (TU0) and Title Update 6 code and XUI scenes.

| Mode | Players | Needs | Restored |
| --- | --- | --- | --- |
| Online campaign co-op: Quick Match, Custom Match (host criteria), Join Friend, Invite, Host | 2 | Base or TU6 | yes |
| Privacy: anyone, friends only, invited only | 2 | Base or TU6 | yes (session privacy is read from the game's own option) |
| Join in progress into a running city (the host is asked) | 2 | Base or TU6 | yes, through the game's own request on TCP port 7940 |
| Drop-out: the partner leaves and the host goes on; host quit ends the guest's game | 2 | Base or TU6 | yes (game logic) |
| Agency Olympics and time trials in co-op | 2 | Base or TU6 | yes (game logic) |
| Street Race, mini games (Rocket Tag, races, checkpoint chase) | exactly 2 | TU6 + Free-For-All (Getting Busy for the mini games) | yes (game logic) |
| Keys to the City session type | 2 | TU6 + Free-For-All | yes, native; the port's cheats stay off online |
| System Link (LAN broadcast) | 2 | Base or TU6 | yes, named Local Network (LAN), the game's own LAN mode with no service ([Local Network (LAN)](#local-network-lan)); not validated in play |
| Arena, deathmatch, star, sphere, developer sessions | 16 | none found reachable | no (left as shipped) |

- One player per PC. There is no split screen.
- The host is the server (`cNetServerManager`) and the guest is a client. Per partner, the game opens one TCP stream
  (host listens on 1002, guest connects from 1000) and one VDP datagram socket (port 1000, at most 1024 bytes).
  Join-in-progress requests use a second TCP stream on 7940. There is no host migration.
- The game exchanges no protocol version. Base and TU6 serialize different objects, so they never meet: the online
  service keeps a Base pool and a TU6 pool.

### Compatibility

The service keeps Base and TU6 apart: it compares the game id (`crackdown-recompiled-pc`), the protocol (1), the pool
(`base` or `tu6`) and the online build (`kOnlineBuild`, 3; a client of another build never meets this one). The
operating system, graphics API, resolution, language and presentation settings are not compared. The lobby protocol
stays 1, so the public 1.0.0 client still signs in and lists sessions, but its online build 2 is kept out of every
session with this build 3: the two frame-pacing implementations never simulate together.

Content is compared by exact equality. The host publishes the content of its own machine as the session's `requires`
(the Worker accepts it only when it equals the content the host announced in `hello`), and a joiner is refused unless
its own content is the same. A side that lacks content or has extra content is refused in both directions, because
the game does not exchange licenses and a pack that one PC has and the other lacks changes what each PC simulates.
The refusal is named: `content_missing` (the session needs content you lack), `content_mismatch` (you have content the
session does not), `getting_busy_mismatch`, `content_unknown` (a session that states no content is never joinable) and
`content_unverified` (a pack folder on this PC could not be verified, so neither hosting nor joining is allowed until it
is fixed). The same codes apply to searches, public lobbies, invitations and an invitation accepted later. A player
whose content differs stays visible in the friend list and the lobby, marked with the reason, and cannot be invited
or joined. Different content never changes the player's saved settings.

The notice is shown in game through the existing notice overlay, in the game language (13 languages). The overlay font
draws Latin-1, and Japanese when MS Gothic is installed; a text it cannot draw (Czech, Polish, Hungarian, Korean,
Traditional Chinese, and Japanese without that font) is shown in English.

Title Update 6 tracks two masks for each player: the DLC features in use (for example a pack's agent, or Street Racing)
and the capabilities of the installed packs (Four-Play 1, Free-For-All 3). Its rule is that each side has the
resources for every feature the other uses. The game applies it to matchmaking results and on a screen that has both
players' masks (taken to be the lobby). An invitation goes through no search, and no check was found on the way into a
running game, so the port runs the game's own function (`82409930`) on every join and refuses a mismatch before
anything reaches the service.

- **Getting Busy** is a license, not a resource: it does not change the capabilities, and the game offers a feature
  when either player has it. The licenses are never exchanged, so each PC enables features 5, 8, 9 and 10 from its
  own license and the two simulations can diverge. A different setting on each side is therefore refused
  (`getting_busy_mismatch`) on TU6 until a deterministic negotiation is proven; Base has no Getting Busy code, so the
  setting is not part of its content.
- **Base** has no DLC rule of its own, so the content comparison above is the only check there.

## How it works

- **Profile** (`src/online_live_hooks.cpp`): the title's sign-in, privilege, XUID and name wrappers answer for the
  online player only while Online play is signed in. The XUID is synthetic (`VirtualXuid`). Saves are created through
  the SDK profile and never read the title-visible XUID, so going online does not move them.
- **Sign-in verification** (`src/title_storage.cpp`): before the game treats a player as signed in to LIVE, it
  downloads its XUID ban list (`banner00`-`banner31`) from Xbox LIVE title storage. The "Signing In to Gamer Profile"
  dialog waits for that. While Online play is on, the port answers the storage path, download and upload calls: the ban
  list is empty (bans are the online service's job), every other file does not exist, and uploads fail. Nothing is
  stored, so per-player title storage is not available. The game is told when the LIVE sign-in comes or goes; a
  reconnect shorter than 10 seconds is not reported.
- **First screen** (`src/live_calls.cpp`): a LIVE player waits there until the marketplace content counts are read.
  The runtime refuses that call for the online player, so the port answers it with no offers.
- **Friend list:** the game's friend enumerator pages the online service's friend list, 100 friends at a time. Each
  friend is shown online or offline only; rich presence and joinable sessions are not filled in. The service also
  knows whether a friend's game is running or only their launcher is (`presence.game`, sent by the game once it pumps
  the service, never by the launcher): the launcher keeps showing them online, the game's Invite Friend picker lists
  them as "In the launcher" and does not offer them, and the Worker refuses an invite to or from a connection that is
  not a running game (`not_in_game`). Closing the game before answering ends the invitation for both (`game_closed`).
  The title reads the list once and again only on an `XN_FRIENDS_*` notification or a timer, so the port broadcasts
  `XN_FRIENDS_PRESENCE_CHANGED`, `FRIEND_ADDED` or `FRIEND_REMOVED` (`FriendListWatch`) when the list it last read
  differs from the service's. A friend on another build stays online in every list and is flagged
  "Game versions do not match"; an invite to a friend on another game version or still in the launcher is refused here without a request, and an invite
  the service refuses (content, Getting Busy, version) shows its reason on screen for five seconds the moment it is known, and
  in the log as `invite send result=1627 reason=...`. Base puts an invitation whose overlapped ends with a non-zero extended
  error back in its queue and resends it (TU6 drops it and pauses); only the extended error decides this. A permanent refusal
  (version, content, Getting Busy, not in game, not a friend) therefore completes at once with the failure in the result and a
  zero extended error, so neither title resends it; a transient failure keeps the extended error and the five-second delay,
  and its notice shows once per friend and reason. The friend records also carry the reason as presence text, in English; the
  title copies the records whole and no guest code was found that displays that text.
- **Sessions:** XSessionCreate, Delete, Leave, Start, End, SearchEx and SearchByID are answered by the online service
  through `src/player_match*.cpp`. The service fills real session info, search results and the accepted invite. A
  call the service refuses fails as the game expects; nothing reports a success that did not happen. Only a session the
  game creates on a peer network (`XSESSION_CREATE_USES_PEER_NETWORK`, which every online menu session sets) belongs to
  the service; any other, System Link's among them, is left to the runtime and never published. Delete, Leave, Start and
  End act on the online session only when they name its handle, so a late call or answer for an earlier session cannot
  end a newer one.
- **Session information and filters:** the contexts and properties the game sets on its hosted session travel with the
  advertisement and come back in each search result, so Match Selection shows the host's own data. A search leaves out a
  host whose queried context or build stamp differs, unless either side chose that filter's "any" value; skill levels
  only rank, in the game. A stranger's public session carries these values but no QoS data, so it shows no ping.
- **XNet and sockets** (`src/online_net_hooks.cpp`, `src/netplay/`): keys, XNADDR and in_addr translation, connect
  status and QoS use synthetic addresses in 10.83.0.0/16 (XNADDR tag `CKDN`). The game's sockets to those addresses
  become a reliable ordered byte stream (`reliable_stream`) and datagrams over one UDP socket. That socket uses the first
  free port of 7001-7004, then any free port. Sockets to other addresses (Massive ads, the Havok debugger) keep the SDK
  path. The game's network thread waits for either of its two sockets, which needs SDK patch 0183: without it the
  runtime waits for both, and a host never reads a joining player. While a session is open that wait is cut into short
  slices, each preceded by a transport pump, so a thread waiting for a socket also completes its receives.
- **Co-op timing** (`src/lockstep_timing.h`, `src/coop_fps.h`): the game's co-op is lockstep. Each peer sends its input
  for the current frame number and advances only when it has the other's input for it. After 10 seconds without an
  advance (30 below frame 10) the game ends with "The other player's system is not responding". Both peers therefore run
  one **shared simulation rate** and one logical frame per simulation update: **60 FPS** by default, or **30 FPS**
  compatibility. The host's choice is the ceiling; a guest configured at 30 asks for 30 and lowers the whole session
  before the first shared tick. The session never runs above 60: 90, 120, 144, 165, 240 and Unlimited never run in
  co-op, and anything above 60 becomes 60.
  The two caps travel in the existing peer ping, so the rate is exchanged without a new service message, and while the
  other player is in the party the world does not step until both values are known. The agreed rate is fixed for the
  session; a later local or peer change does not move it. 60 uses the same title variable-step mode and frame limiter as
  single-player 60; 30 uses the shipped fixed 1/30 s step. There is no position or camera interpolation and no repeated
  image: every step draws the world as it is on both players. The player's own Frame rate is never modified and applies
  again when the session ends. The log line reads
  `Frame rate: 60 FPS co-op session, 60 simulation and presentation` (or `30`), and the `co-op lockstep` lines show the
  shared frame number advancing.
- **Co-op game speed:** one title tick is a whole main-loop frame, not the simulation update alone: after the update
  the main loop's post-update work and the timing update also do per-tick work, which they skip while the title holds
  the frame for the other player's input. Every co-op frame therefore runs exactly one simulation update with the
  shared 1/60 s (or 1/30 s) step, as on the console. A PC that cannot hold the shared rate slows both players to its
  pace: the faster one draws held frames while it waits, and both worlds stay identical. Running extra updates inside
  one frame to keep real time (an earlier build did) skips that per-tick work for the extra ticks, a different number on
  each PC, and ended matches with the game's sync error (network error 8). A frame that is still waiting for the other
  player's rate is held the same way. Single-player is unchanged.
  Every 10 seconds while a session runs, `Co-op pacing:` reports the negotiated rate, the frames, the ticks, the updates,
  real and game time, their ratio, the step and frame time, and the held frames: a speed below 1.000x on both PCs
  means the slower player sets the pace. The `GPU performance:` line next to it names what limits the frame.
- **Sync error dump:** the game's sync check compares a checksum of both players' body positions. At the first network
  error 8 of a run the log gets the checksum manager's own values (`[XSESSION]`), to compare between the two players' logs.
  `host aborts the network game` and `the host ended the network game (message 173)` mark the host's abort, which the
  other player reports as network error 0; `network screen leaves` names the frontend screen state that started it.
- **Local picture settings:** the field of view and the aspect ratio change only what each PC draws. The game decides from
  every player's camera how often and how precisely a character is simulated, so in co-op that test sees the original
  70 degrees and 16:9 on both PCs (`src/field_of_view.h`, `crackdown_simulated_camera_aspect`). Render resolution,
  anti-aliasing, filtering and language are never read by the simulation, and none of these settings is compared or sent.
- **60 FPS step corrections:** co-op at 60 uses the same corrections as single-player 60, from shared state only: the
  vehicle action runs on every second shared frame number, the crowd hooks start from empty state when the rate is agreed,
  and the half-step factors use a square root, which rounds alike on Windows and Linux. At 30 the title's own code runs.
- **Ocean in co-op:** below the wave band the game's water height adds two wave layers it reads from GPU-rendered
  textures, and the renderer copies those back without waiting for the GPU, so two PCs read different bytes and the
  sync check fails near the water (network error 8). In co-op the water height is the calm surface on both PCs, the
  answer Title Update 6's own query gives in its multiplayer modes (`src/coop_ocean.h`). The rendered waves are
  unchanged; vehicles and players float on the calm surface. Single-player keeps the wave heights.
- **Co-op input:** each peer simulates both players from the pad input alone. While there is a co-op session the mouse
  therefore moves the right stick instead of turning the camera directly, and **Free Aim is off** (it would change
  targeting on one machine only). Both return afterwards.
- **Transport:** each pair tries direct UDP, first with the LAN and public candidates, then STUN, hole punching and
  UPnP. If those fail it falls back to the service's relay. The relay is the same channel and needs no new protocol.
  `[NETPLAY] peer routed ... transport=` in the log says which one each partner uses.
- **One session system:** the launcher, the in-game Guide replacement and the game's menus all use the same
  `OnlineService` (`src/online_runtime.cpp`). Online play Off never creates it, so nothing connects.

## Identity, friends and invites

- `online_identity.ini` in the user folder holds a private 64-hex token. The service stores only its hash. The friend
  code and the XUID are derived from the token. A second process on the same user folder gets a temporary identity after waiting 2.75 s for the first to exit
  (the launcher on its way out); a named test instance (`CRACKDOWN_ONLINE_INSTANCE`, set by `online-instance.ps1`)
  never does: it keeps waiting and shows "Another Crackdown process is using this user folder."
- Friends are added by friend code or from the Lobby. Requests can be accepted or declined, and friends removed.
  Presence and invites come from the service. The game's own friend list reads the same list.
- The game's own "Invite a Friend" (XInviteSend) invites through the service once the hosted session is known. The
  call succeeds only when the service accepted every invitation; a refusal is reported after five seconds, because the
  Base game resends a failed invitation on its next frame. The runtime's version of the call must not run: it fails and
  keeps 59 KiB of the game's 512 KiB XAM workspace each time.
- The Guide replacement (`src/invite_ui.cpp`) opens where the game opens the Xbox Guide: invites, friend requests and,
  while hosting, friends to invite. An arriving invite opens it once. Accepting or declining an invite closes it. While
  it (or the cheat menu or the achievements list) is up, the game reads a neutral pad and no keystrokes: the frontend
  menus read XInputGetKeystroke, so its wrapper is hooked too (`src/overlay_keystroke.cpp`). Input returns only once
  everything pressed in the overlay is released.
- Accepting an invite joins the host's party first. The game is told (XN_LIVE_INVITE_ACCEPTED) only after the party's
  advertisement has been read, because it carries the host's QoS listen data: the game's own join probes the inviter
  with XNetQosLookup and, without that data, fails the probe and restarts its search-by-ID forever. Without the data
  within 60 seconds the party is left (`host_advertisement_missing`). The game then runs its original chain: search by
  ID, QoS probe, leave any session it is in, create the guest session, connect. A session the invited guest's game
  hosts in the meantime is kept local and never advertised.
- **Invitations exist only in the game.** The launcher shows no invitation card and cannot accept one: a friend is an
  eligible recipient only while their game is running, and a friend who only has the launcher open stays "Online" in
  the friend list but is not offered by the game's Invite Friend picker. The title polls `XamInviteGetAcceptedInfo`
  until the call fails, so the hook hands an accepted invitation over once (`TakeAcceptedInviteInfo`); the search-by-ID
  and QoS answers keep reading the invitation until the join ends or the 60 second expiry gives the seat back.
- "View Gamercard" shows the player's name and status in the Guide, nothing else.
- **F3** switches the ping display (round trip to the partner, below the FPS counter).

## Launcher Online page

Between Controls and Achievements, with Settings, Friends and Lobby tabs; keyboard, mouse and controller; English and
Brazilian Portuguese. Settings: Online play, Online name, Show me in Lobby, Ping display, the Connection test. The Lobby
tab lists players and the sessions the service really advertises, with their pool, size and whether you can join.
Joining happens in the game's own menu, so the list has no join button.

**Connection test gate:** with Online play on, Play asks for a Connection test first. A result that needs the relay
still passes, so players behind strict NATs can play.

## Cheats online

With Online play on, every port cheat is off, whether or not a session is open. Turning Online play on writes each saved
cheat Off in the player's settings (once, also for an old file that holds cheats with Online play on); the cheats the
running game reads, and the session changes made from the cheat menu, are cleared, and the cheat hooks read nothing but
Off. Turning Online play off does not bring any cheat back. The launcher's Cheats page then reads "Cheats are disabled
while Online Play is enabled" and has no controls, and F10 in game shows that text as a short notice instead of the cheat
menu. A command-line or environment override of Online play locks the cheats the same way. Nothing is written to the
save. The game's own Keys to the City mode is untouched.

## Logs and Bug Reports

Online lines start with `[ONLINE]`, `[SIGNIN]`, `[XSTORAGE]`, `[XSESSION]`, `[XNET]` or `[NETPLAY]`. A
finished sign-in reads `[SIGNIN] title profile state=2`. They stay in the session log even with
Detailed logging off, so Bug Reports carry them. Each log site is rate-limited: a burst, then one line per second, and
the next line written counts what was dropped. `[XNET] game stream|vdp sent|received` lines show the first six
transfers the game itself made on each session socket (size and first two bytes), and the totals when it closes: they
tell where a join stopped. An invite reads, in order: `invite accepted in guide`, `accepted invite host advertisement
read`, `invite delivered`, `invite info`, `search by id`, `qos lookup ... with_host_data=1`, `open role=guest`,
`join session=`, `secure link requested`/`up`, `connect handle=` (guest) and `accepted handle=` (host). The Guide logs
when it takes and releases the controller. In co-op, `co-op lockstep started|running|stalled|resumed|ended` lines give
the frame number and the traffic of the open game sockets (progress every 10 s at first, then every minute; one line when
the frame stops for 2 s), and `game network error type=2` marks the game's timeout. `type=8` is the game's sync check:
the two players' world checksums differ for the same frame, and the game ends the session with its "connection lost"
message; `type=3` then repeats every frame until the session is torn down. The first `type=8` of a run is followed by
`sync checksum` lines (the sum, then each object class and object with the exact bits of its value); comparing them
between the two players' logs names the classes that diverged. A party member shows "Connected" only once the game's own traffic from that
player arrives; before that it reads "Connecting", with the transport and ping. Before writing, public IPv4 addresses and friend codes become tags that
only match within one run (`src/online_log.cpp`). Session and connection state changes also go to the diagnostic
history that crash reports include (category `online`). The token is never logged.

## Local Network (LAN)

The game's original Xbox 360 System Link, named Local Network (LAN) in every menu language (`tools/localization/
online_names.py`, and the pt-BR catalogs for Brazilian Portuguese). The game runs its own search, host and join code,
and the port carries its traffic between the two PCs. Nothing goes to the online service, no account takes part, and
**Online play** can be on or off: online co-op and Local Network are in the same menu, and neither needs a launch
option.

- **Start and stop** (`src/system_link.cpp`): the game's network start for a session without Xbox LIVE opens System
  Link (824613C8 in Base, 824B38E8 in TU6), and its network shutdown closes it (82460D60 / 824B3280). Only one of an
  online session and System Link is open at a time.
- **The game's protocol** is unchanged: search and reply broadcasts on UDP port 1001, a TCP stream on 1002, VDP
  datagrams on port 1000 and join-in-progress on 7940. These stay inside the port (`GuestSockets`), so the PC binds
  nothing at those numbers.
- **Between PCs** (`src/netplay/lan_session.cpp`): every packet has a 32-byte header with a magic, protocol version,
  port build, guest version, content mask, frame rate cap, instance id and sequence number. UDP 31001 is shared by the
  copies on a PC for the broadcasts, and each copy also takes the first free of UDP 31002-31005. Broadcasts go to each
  network's subnet, to 255.255.255.255 and to this PC's own data ports. Packets from outside the local network, and
  malformed or oversized ones, are dropped.
- **Compatibility:** a copy with another port build, game version or content never becomes a peer. A host answers its
  search with a refusal, and the searching player sees the reason on screen.
- **Frame rate:** the packets carry each copy's cap, and both agree 30 or 60 before the shared simulation steps, as
  online co-op does.
- **Identity:** the runtime gives every PC the same XUID, so while System Link is open the game is told one per running
  copy. Both players keep the runtime's default player name.
- **Firewall:** UDP 31001-31005 must be able to reach the game from the local network. The port changes no firewall
  setting. Windows asks the first time; a direct cable between two PCs is usually treated as a **Public** network, so
  allow that too for such a setup, or mark the network Private.
- **Online options in the menu:** they need Online play on and connected. When the host/join popup opens without
  that, a notice in the game language says whether Online play is off or the service is not connected, and that Local
  Network games are still available.
- **Log lines** start with `[SYSLINK]`: discovery started, peer found or gone, session found, connected (role, peer
  frame rate, ping), refused, closed, and the popup's online state (`multiplayer menu online=`). The `Frame rate:`,
  lockstep and network error lines name the mode (`System Link` or `Online`).

### Testing Local Network

Two instances on one PC, with no Internet connection needed:

```powershell
.\tools\online-instance.ps1 -Name a
.\tools\online-instance.ps1 -Name b
```

`-Lan` may be added to leave out the online summary lines; it changes no setting, so an instance keeps its Online play
choice. In both, open the game's multiplayer menu and choose **Host/Join Local Network Game**; host in A and join from
B.

Between two PCs without the Internet:

1. Connect both to the same router or switch, with its Internet cable unplugged, or join them with one network cable.
2. Put the same build of the port on both, with the same game files, game version and DLC.
3. Start both, allow Crackdown through the firewall if asked, host on one and join from the other.
4. Play for several minutes: movement, combat, vehicles, leaving and hosting again. Keep both logs, and compare the
   `Frame rate:`, `Co-op pacing:` and `[SYSLINK]` lines.

## The online service

One Cloudflare Worker, `crackdown` (`server/crackdown`), serves online play and bug reports at
`wss://crackdown.saulobenigno.workers.dev`. It refuses other games, other protocols, unknown pools and malformed
messages, and applies quotas per account and per address. Its dashboard, deploy steps and storage are described in
[server/crackdown/README.md](../server/crackdown/README.md), the protocol in
[server/crackdown/PROTOCOL.md](../server/crackdown/PROTOCOL.md). The game needs no local server and no setting.

## Testing with two instances

Deploy the Worker first ([manual steps](../server/crackdown/README.md#deploy-manual)). Build as usual
(`.\tools\build.ps1 -Run`), close the game, then start each instance from its own terminal:

```powershell
.\tools\online-instance.ps1 -Name a
.\tools\online-instance.ps1 -Name b
```

1. Each instance has its own folder under `build\online-instances`, with its own settings, identity, saves and gameplay
   port. The script refuses to start an instance whose folder is in use (a process with its `--user_data_root` or a held
   `online_instance.lock`) and never closes anything for you. The main user folder is only read, for its settings; no save, profile or DLC is copied. `-PrepareOnly` sets
   the folders up without starting the game.
2. In both launchers turn **Online play** on in the Online page and run the **Connection test**.
3. Add one instance's friend code on the other and accept the request.
4. Host from A's game menu and join from B (Join Friend or Invite). Both must reach the same campaign and keep playing
   for several minutes. Check movement, leaving and rejoining, and look at the `co-op lockstep` lines and
   `[NETPLAY] peer routed ... transport=` in each log. Two instances on one PC connect locally, so test the relay and
   NAT behaviour with a second PC on another network.
5. The dashboard's Sessions tab shows the match while it runs and after it ends.

A new instance plays the base game. To test Title Update 6 or DLC, install it from that instance's own DLC page.
Two controllers are not enough on their own: all pads feed Player 1 of the focused window.

## Commands

Tests (headless):

```powershell
.\tools\test.ps1 -Online                 # client, Worker, loopback integration, instance tool
.\tools\test.ps1 -Online -RuntimeConfig RelWithDebInfo   # also the session lifecycle on the patched runtime
.\tools\worker.ps1 -DryRun               # bundles the Worker, uploads nothing
```

On Linux, `tools/test.sh online` also runs the TLS client against a throw-away local TLS front, and the integration
against the Worker logic on loopback (Node 22.13 or later).

## Not verified or not done

- No match has been played, between two PCs or two instances, against the deployed Worker.
- **DLC rule in play:** verified headlessly only. That a running TU6 host publishes both masks has not been observed,
  and a Base pair with Four-Play on one side has not been examined.
- **Custom Match filtering** follows the game's own match rule. Xbox LIVE's server-side query is not in the game
  files, so how it compared the other values is unknown.
- **Invitations, View Gamercard and Match Selection** are verified headlessly only.
- **Join in progress:** a connect to port 7940 before the host listens is refused, as TCP would be. Whether the game's
  own listener is always up in time is unverified.
- Voice chat is not supported: the SDK has no voice, and `XUserMuteListQuery` answers that nobody is muted.
- **Co-op determinism** is not verified in play.
- **Co-op shared FPS:** the 60/30 negotiation matrix, the fixed session rate, the 60 Hz logical tick, one update per
  frame at mixed frame rates, latency and resends, and the return to the player's own setting are covered headlessly
  (`coop_fps_tests`, `sync_guest_*_tests`, which run the game's own lockstep and sync check). Those tests stand in for
  the world and the main loop's post-update work, so a running two-PC match has not validated gameplay yet. 60 FPS is not declared working in play until that manual
  test passes; the `Frame rate:` line, the shared frame number and the `Co-op pacing:` line (speed near 1.000x on both
  machines) are the evidence to compare between the two.
- **Local Network (LAN)** is covered headlessly (`netplay_lan_session_tests`, and `crackdown_session_*_runtime_tests`,
  which run the game's own stream connect and the host's own search poll, select and recvfrom over it, in Base and
  TU6). No game has been played over it, between two instances or two PCs, on either platform.
- Session calls complete the title's XOVERLAPPED; no APC is delivered (none was found that the game uses).
- The Guide replacement sends no XN_SYS_UI notification.
