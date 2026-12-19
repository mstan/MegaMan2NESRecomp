#!/usr/bin/env python3
"""Build Bass's compact character strip (bass.png) from the MM10 Bass sheet.

Credits: Bass sprites from Mega Man 10, ripped by Random Talking Bush
(The Spriters Resource). Original character graphics: Capcom.

Usage:
    python3 tools/make_bass_sheet.py SOURCE_SHEET.png OUTPUT.png [--cell-height N]

SOURCE_SHEET is "Mega Man 10 - Bass, Treble and Reggae" (525x922) as
published by The Spriters Resource. The output is deterministic.

Output format (read by the character loader in src/mm2_proto.c):
  * RGBA, width POSES*CELL_W + 16 (1600), height 1 + CELL_H (49 by default).
  * Row 0 is the palette: pixels (0,0)..(5,0) hold the six opaque colours.
    The loader gives them fixed roles by position:
        [0] outline       (any special weapon: the native outline colour)
        [1] "light" role  (any special weapon: the weapon's light colour)
        [2] "accent" role (any special weapon: the weapon's accent colour)
        [3] face lines, [4] white, [5] skin   (always keep their colours)
    Indices 0-2 form sprite layer 0 and 3-5 sprite layer 1. The rest of row 0
    is transparent.
  * Pose p (0..32, the pose enum order of src/mm2_proto.c, IDLE0..STEP1)
    occupies the CELL_W x CELL_H cell x in [p*48, p*48+48), y in [1, 1+CELL_H).
    Transparent background (alpha 0); every opaque pixel is exactly one of
    the six palette colours.
  * The 16x16 life/1-up head occupies x in [1584, 1600), y in [1, 17).
  * Art faces left; the game mirrors it when facing right.
  * Anchor: cell pixel (bx, by) is drawn at screen offset (bx - 24, by - 28)
    from the MM2 player object, the same frame the Proto Man loader uses
    (standing feet on cell row 39).

Placement: each pose names a source frame and the cell position of that
frame's top-left corner in an unclipped layout. Side-view frames put the
first pixel of the helmet's top row (the far fin) at cell column 17, so the
head stays steady while legs and arms animate; grounded frames stand on row
39, airborne frames keep the helmet at its standing height, ladder frames
keep the legs where the climbing pose has them, the teleport frames keep the
rip's own alignment with the standing frame, and the rest follow Proto Man's
matching pose. A
pose that would extend below the cell is raised just enough to fit; the
script reports those shifts (use --cell-height 48 to keep every pose at
its unclipped position).
"""
import argparse
import sys

from PIL import Image

SOURCE_SIZE = (525, 922)
CELL_W = 48
ANCHOR = (24, 28)
HEAD_SIZE = 16

# The rip uses exactly six colours (Bass's two NES sprite palettes). In the
# game both of its blacks are black; the rip draws the outline index as dark
# grey (64,64,64) only to tell it apart from the face lines. Here the outline
# is black again and the face lines are an imperceptibly lighter black, so the
# loader can still tell the two indices apart by value.
#
# Weapon roles follow MM10's own recolours (the rip's "Palettes" row): every
# special weapon turns the orange fins its light colour and the grey armour
# its darker accent colour (Water Shield: light-blue fins, blue armour), the
# same split the Proto Man sheet gets (grey -> light, the larger red -> accent).
PALETTE = [
    (0, 0, 0),        # [0] outline              <- source (64,64,64)
    (248, 152, 56),   # [1] orange fins and trim <- source (248,152,56)
    (112, 112, 112),  # [2] grey armour          <- source (112,112,112)
    (8, 8, 8),        # [3] face lines and eyes  <- source (0,0,0)
    (248, 248, 248),  # [4] white
    (248, 216, 168),  # [5] skin
]
SOURCE_COLOURS = {
    (64, 64, 64): 0,
    (248, 152, 56): 1,
    (112, 112, 112): 2,
    (0, 0, 0): 3,
    (248, 248, 248): 4,
    (248, 216, 168): 5,
}

# Source frames (x, y, w, h) on the MM10 sheet, from its highlighted boxes.
FRAMES = {
    'beam':     (1, 12, 8, 32),       # Teleport
    'tfull':    (10, 12, 24, 32),     # Teleport, larger materialize frame
    'tpart':    (35, 28, 24, 16),     # Teleport, flat materialize frame
    'idle':     (110, 12, 24, 32),    # Idle
    'inch':     (160, 12, 24, 32),    # Inch Walk
    'walk0':    (185, 20, 32, 24),    # Walk: stride
    'walk1':    (218, 12, 24, 32),    # Walk: passing
    'walk2':    (243, 20, 32, 24),    # Walk: other stride
    'jump':     (301, 12, 32, 32),    # Jump
    'climb':    (334, 12, 24, 32),    # Climb (its neighbour is the mirror image)
    'climbtop': (384, 20, 16, 24),    # Climb: over the top
    'dash':     (401, 20, 32, 24),    # Dash
    'hurt':     (434, 12, 32, 32),    # Hurt
    'sh_fwd':   (69, 67, 32, 32),     # Shoot / Idle, forward
    'shw0':     (135, 75, 32, 24),    # Shoot / Walk
    'shw1':     (168, 73, 27, 26),
    'shw2':     (196, 75, 32, 24),
    'shj_fwd':  (313, 67, 32, 32),    # Shoot / Jump, forward
    'shc_fwd':  (436, 71, 32, 31),    # Shoot / Climb, forward
    'th_idle':  (1, 128, 32, 32),     # Throw (Rebound Striker) / Idle
    'thw0':     (34, 136, 32, 24),    # Throw / Walk (unused in MM10)
    'thw1':     (67, 134, 27, 26),
    'thw2':     (95, 136, 32, 24),
    'th_jump':  (156, 128, 32, 32),   # Throw / Jump
    'th_climb': (189, 129, 32, 31),   # Throw / Climb
}

# (pose name, source frame, cell x, cell y of the frame's top-left corner)
POSES = [
    # MM10's blink frame is left out: IDLE0..3 each last 8 frames of a
    # 32-frame loop, so a blink in one of them would flash twice a second.
    ('IDLE0',            'idle',     12, 8),
    ('IDLE1',            'idle',     12, 8),
    ('IDLE2',            'idle',     12, 8),
    ('IDLE3',            'idle',     12, 8),
    ('JUMP_GUARD',       'jump',      7, 14),   # no shield: the open jump
    ('HURT',             'hurt',      8, 13),
    ('RUN0',             'walk0',    10, 16),
    ('RUN1',             'walk1',    14, 8),
    ('RUN2',             'walk2',    10, 16),
    ('JUMP_FIRE',        'shj_fwd',   6, 14),
    ('FIRE_RUN0',        'shw0',      8, 16),
    ('FIRE_RUN1',        'shw1',      8, 14),
    ('FIRE_RUN2',        'shw2',      8, 16),
    ('FIRE_IDLE0',       'sh_fwd',    7, 8),
    ('FIRE_IDLE1',       'sh_fwd',    7, 8),
    ('JUMP_OPEN',        'jump',      7, 14),
    ('LADDER0',          'climb',    11, 7),    # centred: the game mirrors it to climb
    ('LADDER1',          'climb',    11, 7),
    ('LADDER_FIRE0',     'shc_fwd',   2, 7),    # legs stay where LADDER0 has them
    ('LADDER_FIRE1',     'th_climb',  7, 7),
    ('SLIDE',            'dash',      9, 18),
    ('TELEPORT',         'beam',     20, 8),
    ('TELEPORT_PARTIAL', 'tpart',    12, 24),
    ('TELEPORT_FULL',    'tfull',    13, 8),
    ('LADDER_TOP0',      'climbtop', 16, 13),
    ('LADDER_TOP1',      'climbtop', 16, 13),
    ('THROW_IDLE',       'th_idle',   9, 8),
    ('THROW_JUMP',       'th_jump',   8, 14),
    ('THROW_RUN0',       'thw0',      8, 16),
    ('THROW_RUN1',       'thw1',      8, 14),
    ('THROW_RUN2',       'thw2',      8, 16),
    ('STEP0',            'inch',     12, 8),
    ('STEP1',            'inch',     12, 8),
]

# The 16x16 head. The rip has no front-facing life icon, so this is the
# standing frame's helmet and face (sheet x 115..130, y 17..32): the helmet is
# 19 pixels wide, so the far fin's outer outline column and the near fin's two
# lowest tips are cut, and the cut edges are outlined again. Head-local (x, y).
HEAD_SOURCE = (115, 17)
HEAD_OUTLINE = [(0, 2), (0, 3), (0, 4), (0, 5),      # far fin's cut edge
                (15, 8), (15, 9),                    # near fin's cut edge
                (9, 15)]                             # close the chin line
HEAD_CLEAR = [(0, 11), (0, 12), (0, 13), (1, 13),    # shoulders below the chin
              (0, 14), (1, 14), (2, 14), (14, 14), (15, 14),
              (0, 15), (1, 15), (2, 15), (3, 15), (13, 15), (14, 15), (15, 15)]

# Loader limits (src/mm2_proto.c): pieces per pose and Bass's tile keys.
PIECE_CAP = 48
TILE_CAP = 2048 - 1200


def colour_index(rgb):
    """Palette index of a source colour; -1 for the sheet's background,
    highlight boxes and labels."""
    return SOURCE_COLOURS.get(rgb, -1)


def frame_pixels(sheet, name):
    x, y, w, h = FRAMES[name]
    out = {}
    for cy in range(h):
        for cx in range(w):
            i = colour_index(sheet.getpixel((x + cx, y + cy))[:3])
            if i >= 0:
                out[(cx, cy)] = i
    return out


def build(sheet, cell_h):
    width = len(POSES) * CELL_W + HEAD_SIZE
    out = Image.new('RGBA', (width, 1 + cell_h), (0, 0, 0, 0))
    for i, rgb in enumerate(PALETTE):
        out.putpixel((i, 0), rgb + (255,))
    shifts = []
    for p, (pose, frame, ox, oy) in enumerate(POSES):
        pixels = frame_pixels(sheet, frame)
        if not pixels:
            raise SystemExit(f'{pose}: source frame {frame} is empty')
        bottom = max(cy for _, cy in pixels) + oy
        top = min(cy for _, cy in pixels) + oy
        lift = max(0, bottom - (cell_h - 1))
        if top - lift < 0:
            raise SystemExit(f'{pose}: does not fit a {cell_h}-row cell')
        if lift:
            shifts.append((pose, lift))
        for (cx, cy), i in pixels.items():
            bx, by = ox + cx, oy + cy - lift
            if not (0 <= bx < CELL_W):
                raise SystemExit(f'{pose}: column {bx} is outside the cell')
            out.putpixel((p * CELL_W + bx, 1 + by), PALETTE[i] + (255,))
    hx, hy = HEAD_SOURCE
    clear, outline = set(HEAD_CLEAR), set(HEAD_OUTLINE)
    for y in range(HEAD_SIZE):
        for x in range(HEAD_SIZE):
            if (x, y) in clear:
                continue
            i = 0 if (x, y) in outline else colour_index(sheet.getpixel((hx + x, hy + y))[:3])
            if i >= 0:
                out.putpixel((len(POSES) * CELL_W + x, 1 + y), PALETTE[i] + (255,))
    return out, shifts


def tile_stats(out, cell_h):
    """Count 8x8 tiles the way the loader does: per pose, per layer, every
    grid tile with a pixel of that layer is a piece; identical 2-bit tiles
    share one key across the whole strip, whichever layer uses them."""
    keys, per_layer, most = set(), [set(), set()], 0
    for p in range(len(POSES)):
        pieces = 0
        for layer in range(2):
            for ty in range(0, cell_h, 8):
                for tx in range(0, CELL_W, 8):
                    tile = []
                    for y in range(ty, min(ty + 8, cell_h)):
                        for x in range(tx, tx + 8):
                            q = out.getpixel((p * CELL_W + x, 1 + y))
                            i = PALETTE.index(q[:3]) if q[3] else -1
                            tile.append(i % 3 + 1 if i >= 0 and i // 3 == layer else 0)
                    if any(tile):
                        pieces += 1
                        keys.add(tuple(tile))
                        per_layer[layer].add(tuple(tile))
        most = max(most, pieces)
    return len(per_layer[0]), len(per_layer[1]), len(keys), most


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('source')
    ap.add_argument('output')
    ap.add_argument('--cell-height', type=int, default=48, help='rows per pose cell (default 48)')
    a = ap.parse_args()
    sheet = Image.open(a.source).convert('RGBA')
    if sheet.size != SOURCE_SIZE:
        raise SystemExit(f'expected the {SOURCE_SIZE[0]}x{SOURCE_SIZE[1]} MM10 Bass sheet, got {sheet.size}')
    out, shifts = build(sheet, a.cell_height)
    layer0, layer1, tiles, most = tile_stats(out, a.cell_height)
    if most > PIECE_CAP or tiles + 4 > TILE_CAP:
        raise SystemExit(f'over the loader limits: {most} pieces in a pose, {tiles} tiles')
    out.save(a.output, optimize=True)
    print(f'{tiles} distinct tiles (layer 0: {layer0}, layer 1: {layer1}), '
          f'at most {most} pieces in a pose', file=sys.stderr)
    for pose, lift in shifts:
        print(f'{pose}: raised {lift} px to fit the {a.cell_height}-row cell', file=sys.stderr)


if __name__ == '__main__':
    main()
