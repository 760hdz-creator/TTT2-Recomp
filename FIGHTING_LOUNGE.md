# TTT2 Fighting Lounge (work in progress)

ONLINE MODE -> FIGHTING LOUNGE. Beta 0.0.1 is the first layer of a larger plan: a 3D lounge like TEKKEN 8's
Fighting Lounge, where players walk around as TTT2's own characters, emote, sit on benches to watch, and sit down
at arcade cabinets to fight.

## Concept art

![Courtyard lounge](.github/assets/lounge-concept-courtyard.png)
![Cabinet banks](.github/assets/lounge-concept-cabinets.png)

A temple courtyard at dusk with four banks of five cabinets (01-20), a featured-match screen, benches for
spectators, and the players as TTT2 characters.

## Beta 0.0.1 (now)

Code: `port/src/runtime/kernel/lounge.h`, `lounge.cpp`; the menu row and page in `menu_doc.cpp`.

- A lounge per network: the first game in hosts it, the others join; up to 32 players.
- LOUNGE CHAT: a text chat for everyone in the lounge (80 characters a message).
- 20 cabinets 01-20 as rows of a menu page: sit, ready, leave, a queue per cabinet.
- Both seated players ready: their games walk the online menus to PLAYER MATCH -> QUICK MATCH (unranked), and the search is pinned to
  the cabinet opponent (`ranked::PlanLoungeMatch`). Winner stays, the next in line takes the loser's seat.

Known limits and open items:

- The cabinet match has been played end to end with game instances on one PC (2026-11-06, below), not yet between
  two PCs over Steam (relays, real Steam IDs).
- A host that stalls for more than 12 seconds without leaving splits the lounge in two (its members elect a new
  host; nothing merges lounges yet). A crashed host's lounge record stays listed until it goes stale.
- The pin never falls back to an ordinary search (2026-11-07, not yet tested in game): every search is pinned until
  the match starts or the walk ends. The joining side waits 60 seconds for the host's room; the host's room waits
  120 seconds from its first search for its guest. If either runs out, or a player cancels the search by hand, that
  player's search is cancelled (START, the window's A) and the player walked back to the lounge ("The match could
  not start."); its game reports the match as never started (a Result whose winner is all ones), and the host
  reopens the cabinet with both players seated and not ready. The other player sees the cabinet open and walks back
  too. A host of an older version takes that report as "winner not known" (MATCH OVER after 30 seconds, seat 2
  rotates). Two players that both stay in character select are not timed out.

## Grid and local courtyard (2026-10-25)

The D3D11 presenter now draws a five-column, four-row cabinet grid over the native lounge page. It reads the
existing host-authoritative seats, readiness, queues, player names, chat, and match state; it does not maintain
another lobby or change the network protocol. Both players still have to press Ready. The existing match
handoff, winner-stays rotation, and loser requeue are unchanged.

- Grid: arrow keys / controller D-pad select a cabinet; Enter / controller A sits, queues, or toggles readiness.
- X on the keyboard or controller X leaves the selected cabinet. C / RB opens the existing lounge chat.
- Tab / controller Y switches between the grid and courtyard. Escape / B returns to the grid, then leaves the lounge.
- Courtyard: WASD / D-pad or left stick moves, Shift runs, and left/right arrow keys turn the camera.
- E / A interacts with a nearby cabinet or bench. Q sits in an available cabinet seat or joins its queue without
  toggling readiness. G plays a short placeholder wave.
- Moving stands up from a bench or a cabinet occupied only by you. With two players seated, use X to leave before
  the match begins. Selecting a cabinet in the grid works from anywhere in the courtyard.

The courtyard follows the supplied four-bank coordinates, spawn at `(0, 0, -28)`, six bench anchors, watch-zone
steps, and featured-match board. It uses procedural geometry, a local block avatar, collision bounds, and a
perspective camera. Player silhouettes stand in for fighter portraits. The featured board identifies the playing
cabinet with the largest queue; it does not show match video. This is explicitly labeled **LOCAL BLOCKOUT**.

**Not implemented in this increment:** extracted stage art, animated TTT2 fighters, shared avatar transforms,
shared bench occupancy, native emotes/IK, mouse orbit/camera collision, live spectating, or match video. The
spectate action is labeled unavailable rather than launching a placeholder. The GDI painter uses sorted projected
faces, not the game's scene/depth pipeline; it is a blockout renderer, not the final character renderer.

The presenter caches a 1280x720 BGRA texture and uploads it only when the view changes. All guest menu calls and
lounge actions remain on the game thread; the render thread receives copies. Physical controller buttons are
sampled separately so the game's keyboard bindings (A/S/X/W) cannot trigger menu actions during WASD movement.
The native list remains the fallback without the hardware presenter or if its lounge resources fail.

Verification: `port/tools/test_lounge_view.py --work-dir <existing-temporary-directory>` checks layout and movement;
add `--host`, `--input`, or `--paint` to exercise the production state owner, UI input transitions, or painter.
`--paint --capture` additionally writes synthetic-state PNG previews (requires Pillow for the test only).
`port/tools/test_input_polling.py` covers the physical-only snapshot alongside the existing input regressions.
Standalone checks do not establish that the native match bridge works end to end; the instance test below does.

## Cabinet match on one PC (2026-11-06)

Three game instances on the loopback transport played a cabinet match: B and C joined A's lounge, A and B sat at
cabinet 01, C queued, both pressed Ready. The walk went PLAYER MATCH -> QUICK MATCH -> BEGIN SEARCH, the players
picked their fighters, and the pinned search paired them (A hosted a room reserved for B; B found only that room).
Both reported the same winner, the host recorded `cabinet 01: match 1 over, TTT2 WON`, both walked back to the
lounge, and the rotation worked: the winner stayed, C took the loser's seat, the loser went to the back of the queue.

Fixed on the way: QUICK MATCH opens BEGIN SEARCH's page first (the walk now presses it; character select reports
no frame name, so the walk stops pressing once the page is gone), and the result menu ignores B (the walk back now
chooses RETURN TO MENU). Scripted test presses (`pad_inject<tag>.txt`) now reach the lounge grid.

How to run it: per instance `TTT2_INSTANCE=<tag>`, `TTT2_NET=loopback`, its own `TTT2_SAVE_ROOT` and
`TTT2_SETTINGS_INI`, `TTT2_WINDOW_AT`, `TTT2_FBDUMP=request`. The grid takes input only while its window has focus,
and `fbdump` frames are read before the presenter draws the grid (capture the window from the desktop instead).
Session records of killed instances stay in `%LOCALAPPDATA%\TTT2Recomp\net\sessions`: remove them between runs.

## Host migration (2026-11-06)

The lounge no longer closes when its host leaves. When the host leaves (it sends Closed) or goes silent for 12
seconds (a crash), the members elect the lowest peer id in the last member list the host sent them. That game takes
over the seats, queues and chat, publishes a new lounge record, and the others join it with their usual Hello. A
candidate that does not answer within 12 seconds is passed over. No message or wire format changed.

Matches in progress: a match between two other players keeps going and the new host records its winner; a match
one of whose players was the old host is dropped, and its other player stays seated. A player's last match result
is kept and sent again to a new host. The old host can come back as a normal member.

Tested with three loopback instances: a graceful leave, the old host rejoining, a killed host with two players
seated (seats kept), a pinned match under the new host, a host killed mid-match as a player (match dropped), and a
host killed during the other two players' match (still playing, winner recorded). Not tested yet: two hosts
killed at once, a result that has to be resent, Steam.

## Plan

1. Menu lounge (0.0.1): cabinets, queues, chat, the match flow.
2. 3D room: one stage as the lounge, TTT2 character models as avatars, walking, a third-person camera, positions
   shared over Steam. The same cabinet and queue state as the menu page.
3. Emotes and sitting: an emote wheel, seats at cabinets and on benches, a sitting pose (TTT2 has none).
4. Spectating: watching a cabinet's match live.
5. Presentation: the featured-match screen, cabinet previews.
