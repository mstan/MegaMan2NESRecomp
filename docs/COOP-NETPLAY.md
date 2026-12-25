# Co-op settings and netplay

Enable the separate **Co-op** mod. It automatically enables **Proto Man and
Bass** as a dependency. Co-op's settings own the characters, view and online
controls; the **Characters** and **Starting character** choices of Proto Man
and Bass apply only to solo play. Existing
Two players settings migrate to the new entry, and co-op stays at two players
until **Players** is set to three. The credited
character artwork is bundled; no sprite-sheet or MM4 prompt is needed for
Proto Man or co-op. The separate slide and charge mods require each player's
own Mega Man 4 ROM when enabled. **Players** chooses two or three players for
local play, and each player has a character choice.

Online play is always two players. The host's **Player one character** is the
host and the host's **Player two character** is the guest. The guest's own
choices are ignored for the match and come back afterwards.

The feature remains off by default.

Either player triggers room transitions by default. **Both players must reach
transitions** is an opt-in Co-op setting: a player on a ladder stays visible
at the vertical edge and can climb back into the room. A player falling
through a downward exit waits offscreen without continuing to fall. The native transition starts
when both reach the same exit. Opposing exit requests use Player 1's direction,
regardless of which player reached an edge first. Death or withdrawal of the
partner allows the survivor to continue.
Room movement carries both bodies together, including ladder attachment,
without a departure or arrival beam. Health and equipment remain personal.

Shared screen uses one simulation rectangle. Independent mode uses two
fixed 256-pixel rectangles; split screen, player-one view and player-two
view are local presentation choices. Each peer keeps its own view. Online
shared width is fixed by the host before the first frame, so local resizing
does not change enemy activation or shared-screen movement limits.

**Online controls** chooses **Player 1 bindings** or **Player 2 bindings**
from Controls. Its default follows the local seat: host uses player one's
bindings and guest uses player two's bindings. Assign the controller and
keyboard to those rows in Controls. This
local choice is fixed before the match and never combines players' inputs.
Offline controller/keyboard assignment is unchanged.

The host seals the transition policy, character/stats, slide/charge, weapon switching, widescreen
simulation options, flicker removal, CPU timing and exact source hashes.
Peers use the bundled artwork and, when backports are enabled, read their
own selected MM4 ROM; no ROM, artwork or local path is sent.
The room requires exactly two occupied player seats, through the engine's
co-op seat point (nesrecomp `runner/src/netplay/nes_netplay_seat.h`). A room
with co-op off or unavailable sources is refused; every other mod stays on
online and is part of the session's identity (the engine's `mods` key). Online
spectators are currently unsupported by this co-op profile; a dead player's
view of the surviving partner is separate and remains available.

Netplay is always built for this title (it opts in to the engine's netplay);
every gameplay mod plays online. Disposable test targets may additionally enable
`MM2_NETPLAY_TEST_BOOT` for exact, current-build preadmission fixtures;
production builds never read that fixture environment variable and continue
to reject local save-state loads during an online match.
