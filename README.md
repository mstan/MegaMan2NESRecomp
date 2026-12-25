> [!NOTE]
> A special thank you to Thomu for his extensive playtesting of the Co-op mod, and for his generous support towards the project's development.

# Mega Man 2 Recompiled

**Mega Man, Proto Man and Bass. Together.**

Play *Mega Man 2* on PC or Steam Deck with co-op for up to three players,
Proto Man and Bass as playable characters, Mega Man 4's slide and charge shot,
and widescreen. Every mod is optional: turn them all off and it's the game you
remember.

**[Download](https://github.com/mstan/MegaMan2NESRecomp/releases/latest)** · [Getting started](#getting-started) · [Steam Deck](#steam-deck-steamos-and-linux) · [Features](#features)

<p align="center">
  <img src="docs/screenshots/coop.png" width="852" alt="Mega Man and Proto Man fighting through Flash Man's stage together in 16:9, each with their own health bar">
  <br><em>Mega Man and Proto Man in Flash Man's stage, with separate health bars.</em>
</p>

## Co-op for two or three players

Bring one or two friends through all of Dr. Wily's robots. Everyone is on
screen at the same time.

- **Two or three players.** Choose **Players** in the Co-op settings. Two
  is the default.
- **Pick your hero.** The Co-op settings have a Mega Man, Proto Man or Bass
  choice for each player. Players may pick the same hero. Online, the host
  picks for both players.
- **Your own stuff.** Each player has their own health, weapons, weapon energy
  and E-tanks. Lives and unlocked weapons are shared.
- **Your view.** Play on one shared screen, or side by side in split screen
  with one panel per player.
- **Nobody gets left behind.** Any player can lead into the next room and the
  others come along. Prefer to wait for each other? Turn on **All players must
  reach transitions**.
- **Drop in, drop out.** Hold Select for 1.5 seconds to step out, then press
  it again to jump back in. A fallen player comes back at the checkpoint, and
  the team only loses a life if every player goes down.

Plug in a controller per player, or mix controllers and the keyboard, and
assign them in **Controls**. Two-player co-op also works online; see
[netplay](#netplay)¹.

## Switch between Mega Man, Proto Man and Bass

<p align="center">
  <img src="docs/screenshots/switch.gif" width="448" alt="Mega Man teleports out and Proto Man teleports in, then they switch back">
</p>

Playing alone? Enable **Proto Man and Bass** and press **Select** during a
stage to switch. Health, weapons and progress carry over. In the mod's
settings, **Characters** chooses who you switch between: Mega Man and Proto
Man (the default), Mega Man and Bass, Proto Man and Bass, or Mega Man, Proto
Man, and Bass.
**Starting character** chooses who you begin as.

Bass plays exactly like Mega Man: same jump, shot, damage and weapons. He only
looks different. A Bass-specific mode may follow once this base is stable.

Proto Man has his signature style: a shield that bounces small bullets back while
he jumps, in exchange for taking double damage and firing two shots at a time
instead of three. Set **Proto Man's abilities** to **Same as Mega Man** to have
him play exactly like Mega Man.

## Slide and charge shot from Mega Man 4

<p align="center">
  <img src="docs/screenshots/slide.gif" width="448" alt="Mega Man sliding back and forth along the floor">
  <br><strong>Slide</strong>: Down + Jump to slide under gaps and away from danger.
</p>

<p align="center">
  <img src="docs/screenshots/charge.gif" width="448" alt="Mega Man glowing as he charges, then firing a large charged shot">
  <br><strong>Charge shot</strong>: hold Fire to charge the Mega Buster, then release.
</p>

Two of Mega Man 4's best moves, brought back to Mega Man 2 with their
original animations and sounds. They work for both Mega Man and Proto Man, in
solo play and in co-op. Each can be turned on separately in **Mods**.

These need your own **Mega Man 4 (USA)** ROM, which you select in the
launcher. The graphics and sounds are read from it on your computer; nothing
from Mega Man 4 is included in the download.

## Widescreen

See more of every stage. **Fit** (on by default) fills your window, or choose
a fixed **16:9**, **21:9** or **32:9** view. Menus and cutscenes keep their
original framing; the pause menu stays wide.

<p align="center">
  <img src="docs/screenshots/aspect-21x9.png" width="880" alt="Air Man's stage in 21:9, with Mega Man jumping over an Air Tikki and the next platforms visible far ahead">
  <br><em>21:9</em>
</p>

<table>
  <tr>
    <td width="40%" align="center">
      <img src="docs/screenshots/aspect-4x3.png" width="330" alt="The same Air Man moment at the original 4:3">
      <br><em>Original 4:3</em>
    </td>
    <td width="60%" align="center">
      <img src="docs/screenshots/aspect-16x9.png" width="540" alt="The same Air Man moment in 16:9">
      <br><em>16:9</em>
    </td>
  </tr>
</table>

## Features

| Feature | What it does | Default |
|---|---|:---:|
| **Co-op** | Two or three players at once as Mega Man, Proto Man or Bass, each picking their own hero. Online play is two players. | Off |
| **Learner Mode** | Choose player two, player three or both as learners: they keep hurt reactions without losing health, and return safely beside the leader after fatal hazards or being left behind. Automatically enables Co-op. | Off |
| **High Refresh Rate** | Interpolates camera and object motion at your display rate or a custom 60–360 FPS target. | On (Match display) |
| **Proto Man and Bass** | Choose your characters for solo play and switch between them with Select. | Off |
| **Slide** | Mega Man 4's slide. Needs your Mega Man 4 ROM. | Off |
| **Charge shot** | Mega Man 4's charged Mega Buster. Needs your Mega Man 4 ROM. | Off |
| **Widescreen** | Fit, 16:9, 21:9 or 32:9. | On (Fit) |
| **Quick weapon switching** | L/R shoulder buttons cycle through your weapons and items. Start still opens the menu. | On |
| **No sprite flicker** | Every enemy and shot stays visible, even when the screen is busy. | On |
| **Reduce slowdown** | Keeps the action smooth in crowded rooms. | On |

Turn features on and off in the launcher's **Mods** page. Remap controls in
**Controls**, for controllers and keyboard.

High Refresh Rate keeps gameplay, collision, original animation drawings and
audio at their original speed. It adds about one game frame (16.6 ms) of visual
delay. Actual output depends on the display and hardware; scene changes and
teleports use completed pictures instead of stretching motion across them.
Three-player split screen runs at the game's own frame rate.

In Learner Mode's settings, **Learners** chooses player two, player three or
both, whatever character they play. Player one is never a learner. A learner's
health meter is hidden unless **Show the learners' health bars** is enabled;
weapon energy remains visible. Every player can open their own weapon menu.

Learners never lead: the camera and doors follow the other players. With player
one as the only non-learner, P1 leads alone and P1's death restarts the team.
With three players and one learner, players one and two play normal co-op
together: either can lead, the lead passes to the survivor, and the team
restarts only when both are down. A learner's rescue never spends a life or
stops play. It waits for safe ground beside the leader (player two lands on
the right, player three on the left). In a shared view, being offscreen for
about two seconds also requests a rescue. Online play has two players, so only
player two can be a learner there.

## Getting started

1. [Download](https://github.com/mstan/MegaMan2NESRecomp/releases/latest) the
   Windows ZIP and extract it.
2. Run `MegaMan2Recomp.exe` and select your own **Mega Man 2 (USA)** ROM.
3. Set up your controller in **Controls**.
4. Pick your mods in **Mods**, then press **Play**.

For co-op, enable **Co-op** in Mods, choose the number of players and each
player's character in its settings, and assign a controller to each player in
Controls. For slide and charge shot, select your **Mega Man 4 (USA)** ROM when
you enable them.

No ROMs are included. Use an unmodified Mega Man 2 (USA) ROM. Some dumps carry
an NES 2.0 header with wrong RAM sizes (header bytes 7–11 read
`08 00 00 0a 09`); the game refuses those. A plain iNES header (`00` in bytes
7–15) works; the ROM data itself is the same.

### Steam Deck, SteamOS and Linux

1. Build `MegaMan2Recomp-linux-<version>-x86_64.AppImage` (see *Building from
   source* below). The [releases](https://github.com/mstan/MegaMan2NESRecomp/releases/latest)
   carry the Windows version.
2. Put it in its own folder, for example `~/Games/MegaMan2/`, together with
   your `Mega Man 2 (USA).nes`. The game finds a ROM beside the AppImage and
   keeps its saves and settings in that folder.
3. Make it executable: right-click → Properties → Permissions → *Is
   executable*, or `chmod +x MegaMan2Recomp-linux-*.AppImage`.
4. Steam Deck: in Desktop Mode, use Steam → *Add a Non-Steam Game* and pick the
   AppImage. It then runs from Game Mode. The AppImage reads the Deck's own
   controls as a gamepad; extra controllers can be assigned in **Controls**.

Other Linux distributions work the same way. If the AppImage refuses to start
because FUSE is missing, run it with `--appimage-extract-and-run`.

**Handy controls:** Alt+Enter toggles fullscreen. Press Escape, or both stick
clicks on a controller, for the system menu.

## Sharing a replay

Leave **Replay capture** on in **Mods**. After an offline gameplay problem,
quit normally and send the newest `Mega-Man-2-replay-*.zip` in the
diagnostics folder beside the game. Mention the stage and roughly when it
happened. Each ZIP covers up to about an hour of play and can contain save
data and local paths. Share it privately. See DIAGNOSTICS.md for crash recovery.

## Netplay

¹ Two-player co-op can also be played online from the launcher: one
player hosts, the other joins. Online play uses the Player one and Player two
characters; three-player co-op is local only for now. Both players need the same release, and the host's
mod choices apply to both. If slide or charge shot is enabled, each player needs
their own Mega Man 4 ROM. Each player keeps their own view and controls. See
[co-op and netplay settings](docs/COOP-NETPLAY.md).

## Credits

- **Thomu**: co-op playtesting, and generous support for the project's development.
- **Proto Man sprites**: ripped and edited by **Mister Man**, via
  [The Spriters Resource](https://www.spriters-resource.com/wii/mm9/asset/68438/).
  Original character graphics: Capcom.
- **Bass sprites**: from the *Mega Man 10* "Bass, Treble and Reggae" sheet,
  ripped by **Random Talking Bush**, via The Spriters Resource; cropped and
  aligned by `tools/make_bass_sheet.py`. Original character graphics: Capcom.
- **[lsmmega/mm2](https://github.com/lsmmega/mm2)**: the Mega Man 2 disassembly.
- Built with [NESRecomp](https://github.com/mstan/nesrecomp) and
  [recomp-ui](https://github.com/mstan/recomp-ui).

*Mega Man 2*, Bass and the other characters belong to Capcom. This is an unofficial fan
project; you supply the game.

<details>
<summary>Building from source and developer notes</summary>

### Building

Supply your own ROM: `Mega Man 2 (USA).nes`, payload CRC32 `0FCFC04D`
(MMC1/SGROM). The ROM is never committed or bundled.

```bat
git submodule update --init --recursive
cmake -S . -B build -G Ninja -DNESRECOMP_ROM="Mega Man 2 (USA).nes"
cmake --build build
build\MegaMan2Recomp.exe "Mega Man 2 (USA).nes"
```

`tools/make_release.ps1` builds the ROM-free Windows package.

On Linux, `tools/build-linux.sh` builds the ROM-free AppImage in
`release-linux/`. Build on an older base so the AppImage also runs on SteamOS;
`tools/linux-build.Dockerfile` is an Ubuntu 22.04 image with every
dependency:

```sh
git submodule update --init --recursive
docker build -t mm2recomp-build -f tools/linux-build.Dockerfile tools
docker run --rm -v "$PWD":/src -v "$HOME/roms":/roms:ro mm2recomp-build bash -c \
  "git config --global --add safe.directory '*' && bash tools/build-linux.sh --rom '/roms/Mega Man 2 (USA).nes' --version 0.1.0"
```

`tools/make_bass_sheet.py SHEET.png OUT.png` regenerates the bundled Bass strip
from the Mega Man 10 sheet (needs Pillow).

### Developer options

`--protoman on`, `--coop on`, `--coop-players 2|3`,
`--coop-p1|--coop-p2|--coop-p3 megaman|protoman|bass`,
`--coop-view shared|split|p1|p2|p3`, `--coop-learner off|p2|p3|both`,
`--coop-learner-health on|off`, `--proto-characters megaman-protoman|megaman-bass|protoman-bass|all`,
`--proto-start megaman|protoman|bass`,
`--widescreen fit|16:9|21:9|32:9|off`, and
`--mm4-rom <MM4-ROM> --slide on --charge on`. On the command line co-op
defaults to two players. `--present-out` captures the
presented picture; `--screenshot` keeps the console's indexed picture for
diagnostics. Design notes: [backports](docs/BACKPORTS.md),
[widescreen](docs/WIDESCREEN.md), [weapons](docs/WEAPONS.md),
[co-op](docs/COOP-PLAN.md).

### QA routes

`tests/routes/*.route` are headless input schedules with QA cheats
(`runner/cyc/README.md`, "QA cheats"). `tools/qa_route.py ROUTE` runs a
route natively and `--interp-only`, compares per-frame hashes, writes
screenshots and the instruction starts the interpreter ran (`miss.txt`);
`tools/merge_seeds.py cyc_seeds_usa.txt qa/routes/*/miss.txt` folds those into
the native coverage seeds.

Three-player routes: `coop_trio` (stage entry and movement), `coop_trio_door`,
`coop_trio_withdraw`, `coop_trio_menu`, `coop_trio_survivor`,
`coop_trio_learners` (both learners) and `coop_trio_learner_mixed` (player three
learns, player two takes over the lead); `solo_bass` covers Bass alone and the
Select cycle. Each route's header lists its arguments.
`tools/test_solo_characters.py EXE ROM OUTDIR` checks what Select switches to
for every character set and starting character.

Teleporting uses the game's own respawn: Mega Man's death picks the checkpoint
from his screen (`$0440`, `home/megaman_death.asm` in the
[lsmmega/mm2](https://github.com/lsmmega/mm2) disassembly), so a route pokes
the screen of the wanted checkpoint and drops him into a pit (`$04A0` ≥ `$E8`).

</details>

## License

For this project's code covered by the [PolyForm Noncommercial License](LICENSE),
[PERMISSIONS.md](PERMISSIONS.md) grants standing permission for voluntary
donations, sponsorships, and advertising revenue, including support for broader
development initiatives. Payment must not buy access to the software, games
built with it, or their updates, features, or game content, including early access.

Matthew Stanley has authority from the relevant copyright holders to grant
these permissions for the project's PolyForm-covered code. Third-party
components and code explicitly licensed under other terms retain those terms.

---

<p align="center">
  <sub><b>R.A.I.D. — Retro AI Development</b> · a Discord for AI-assisted retro reverse-engineering, decomp &amp; recomp</sub>
</p>

<p align="center">
  <a href="https://discord.gg/Ad9BwSzctP"><img src=".github/raid-discord.png" alt="Join the Retro AI Development (R.A.I.D.) Discord" width="200"></a>
</p>
