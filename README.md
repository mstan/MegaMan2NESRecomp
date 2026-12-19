> [!NOTE]
> A special thank you to Thomu for his extensive playtesting of the Co-op mod, and for his generous support towards the project's development.

# Mega Man 2 Recompiled

**Mega Man and Proto Man. Together.**

Play *Mega Man 2* on PC with two-player co-op, Proto Man as a playable
character, Mega Man 4's slide and charge shot, and widescreen. Every mod is
optional: turn them all off and it's the game you remember.

**[Download](https://github.com/mstan/MegaMan2NESRecomp/releases/latest)** · [Getting started](#getting-started) · [Features](#features)

<p align="center">
  <img src="docs/screenshots/coop.png" width="852" alt="Mega Man and Proto Man fighting through Flash Man's stage together in 16:9, each with their own health bar">
  <br><em>Mega Man and Proto Man in Flash Man's stage, with separate health bars.</em>
</p>

## Two-player co-op with Proto Man

Bring a friend through all of Dr. Wily's robots. One player is Mega Man, the
other is Proto Man, and you're both on screen at the same time.

- **Your own stuff.** Each player has their own health, weapons, weapon energy
  and E-tanks. Lives and unlocked weapons are shared.
- **Your view.** Play on one shared screen, or side by side in split screen.
- **Nobody gets left behind.** Either player can lead into the next room and
  the partner comes along. Prefer to wait for each other? Turn on **Both
  players must reach transitions**.
- **Drop in, drop out.** Hold Select for 1.5 seconds to step out, then press
  it again to jump back in. A fallen player comes back at the checkpoint, and
  the team only loses a life if both players go down.
- **Pick your hero.** Player 1 chooses Mega Man or Proto Man; Player 2 is the other one.

Plug in two controllers, or use a controller and the keyboard. Co-op also works online; see [netplay](#netplay)¹.

## Switch between Mega Man and Proto Man

<p align="center">
  <img src="docs/screenshots/switch.gif" width="448" alt="Mega Man teleports out and Proto Man teleports in, then they switch back">
</p>

Playing alone? Enable **Proto Man** and press **Select** to teleport between
Mega Man and Proto Man during a stage. Health, weapons and progress carry over.
Choose who you start as in Proto Man's settings.

By default Proto Man plays exactly like Mega Man. Choose **Proto Man mode**
for his signature style: a shield that bounces small bullets back while he jumps,
in exchange for taking double damage and firing two shots at a time instead of three.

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
| **Co-op** | Two players at once as Mega Man and Proto Man, locally or online. | Off |
| **Player 2 Learner Mode** | P2 keeps hurt reactions without losing health, and returns safely beside P1 after fatal hazards or being left behind. Automatically enables Co-op. | Off |
| **High Refresh Rate** | Interpolates camera and object motion at your display rate or a custom 60–360 FPS target. | On (Match display) |
| **Proto Man** | Play as Proto Man, and switch characters with Select. | Off |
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

Learner Mode always applies to player two, whether they are Mega Man or Proto
Man. Their health meter is hidden unless **Show player two's health bar** is
enabled; weapon energy remains visible. Both players can open their own weapon
menu. P1 leads the shared camera and doors. A learner's rescue never spends a
life or stops P1; P1's death
restarts the team normally. A rescue waits for safe ground beside P1. In a
shared view, being offscreen for about two seconds also requests a rescue.

## Getting started

1. [Download](https://github.com/mstan/MegaMan2NESRecomp/releases/latest) the
   Windows ZIP and extract it.
2. Run `MegaMan2Recomp.exe` and select your own **Mega Man 2 (USA)** ROM.
3. Set up your controller in **Controls**.
4. Pick your mods in **Mods**, then press **Play**.

For co-op, enable **Co-op** in Mods and assign a controller to each player in
Controls. For slide and charge shot, select your **Mega Man 4 (USA)** ROM when
you enable them.

No ROMs are included. Use an unmodified Mega Man 2 (USA) ROM.

On macOS, build the app from source; see *Building from source* below.

**Handy controls:** Alt+Enter toggles fullscreen. Press Escape, or both stick
clicks on a controller, for the system menu.

## Sharing a replay

Leave **Replay capture** on in **Mods**. After an offline gameplay problem,
quit normally and send the newest `Mega-Man-2-replay-*.zip` in the
diagnostics folder beside the game. Mention the stage and roughly when it
happened. Each ZIP covers up to about an hour of play and can contain save
data and local paths. Share it privately. See DIAGNOSTICS.md for crash recovery.

## Netplay

¹ Co-op can also be played online from the launcher: one
player hosts, the other joins. Both players need the same release, and the host's
mod choices apply to both. If slide or charge shot is enabled, each player needs
their own Mega Man 4 ROM. Each player keeps their own view and controls. See
[co-op and netplay settings](docs/COOP-NETPLAY.md).

## Credits

- **Thomu**: co-op playtesting, and generous support for the project's development.
- **Proto Man sprites**: ripped and edited by **Mister Man**, via
  [The Spriters Resource](https://www.spriters-resource.com/wii/mm9/asset/68438/).
  Original character graphics: Capcom.
- **[lsmmega/mm2](https://github.com/lsmmega/mm2)**: the Mega Man 2 disassembly.
- Built with [NESRecomp](https://github.com/mstan/nesrecomp) and
  [recomp-ui](https://github.com/mstan/recomp-ui).

*Mega Man 2* and its characters belong to Capcom. This is an unofficial fan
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

#### macOS

Install the prerequisites with [Homebrew](https://brew.sh), then build the
same way:

```sh
brew install cmake ninja pkgconf python sdl2 freetype harfbuzz dylibbundler
git submodule update --init --recursive
cmake -S . -B build -G Ninja -DNESRECOMP_ROM="Mega Man 2 (USA).nes"
cmake --build build
build/MegaMan2Recomp "Mega Man 2 (USA).nes"
```

`tools/build-macos.sh --rom "Mega Man 2 (USA).nes"` builds the release
profile and writes a ROM-free `MegaMan2.app` and `.dmg`
for your Mac's architecture to `release-macos/` (`--no-dmg` skips the disk
image). The app bundles its libraries, so it runs on Macs without Homebrew.

Copy `MegaMan2.app` out of the disk image before playing: settings and save
states are kept inside the app, so it needs a writable location. A ROM placed
beside the `.app` is selected in the launcher automatically. The app is
ad-hoc signed, not notarized: on another Mac, clear the download quarantine
with `xattr -dr com.apple.quarantine MegaMan2.app`.

### Developer options

`--protoman on`, `--coop on`, `--widescreen fit|16:9|21:9|32:9|off`, and
`--mm4-rom <MM4-ROM> --slide on --charge on`. `--present-out` captures the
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
