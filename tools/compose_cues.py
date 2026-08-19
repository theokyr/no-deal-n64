#!/usr/bin/env python3
"""Write the game's cue music as per-part MIDI, in the shape Ableton exports.

The menu theme was written by hand. The rest of the cues -- the board bed, the
banker's call, the offer, the stings that land on a revealed prize -- are
placeholders generated here, in the same key and on the same four instruments,
so the game has a complete soundtrack to be built against and every cue can be
replaced one at a time by opening its folder in Ableton and re-exporting.

Everything is G Mixolydian (G A B C D E F natural), which is what the menu theme
is in, and everything uses the four presets the bank carries: fingered bass,
overdriven guitar, trumpet, and the GM kit. A cue may set its own tempo.

Output matches `tools/mid_merge.py`'s input exactly -- one format-0 file per
part, every note on channel 0, a program change at the top, numeric filename
prefixes fixing the channel order, "drums" in the name routing to channel 9 --
so `make songs` merges these and the hand-written material identically.

    tools/compose_cues.py --out assets/music
"""

import argparse
import os
import struct

PPQN = 96

# General MIDI programs, matching what assets/music/bank.recipe supplies.
BASS, GUITAR, TRUMPET, KIT = 33, 29, 56, 0

# GM percussion keys the kit actually has samples for. Anything else is silent,
# so the drum parts below only ever use these five.
KICK, SNARE, HAT, TOM, CRASH = 36, 38, 42, 47, 49

# G Mixolydian, as MIDI note numbers in the octave starting at G1 (31).
# Degrees are 1-indexed so the note tables below read like a lead sheet.
SCALE = [0, 2, 4, 5, 7, 9, 10]        # G A B C D E F
G1, G2, G3, G4 = 31, 43, 55, 67


def deg(degree, octave=G3):
    """MIDI note for a scale degree (1 = root). Degrees past 7 wrap upwards."""
    index = degree - 1
    return octave + 12 * (index // 7) + SCALE[index % 7]


def write_vlq(value):
    out = bytearray([value & 0x7F])
    value >>= 7
    while value:
        out.insert(0, (value & 0x7F) | 0x80)
        value >>= 7
    return bytes(out)


def write_part(path, name, program, notes):
    """One format-0 SMF: a track name, a program change, and `notes`.

    `notes` is a list of (start_in_beats, length_in_beats, key, velocity).
    """
    events = []
    for start, length, key, velocity in notes:
        on = int(round(start * PPQN))
        off = int(round((start + length) * PPQN))
        if off <= on:
            off = on + 1
        events.append((on, 1, bytes([0x90, key, velocity])))
        events.append((off, 0, bytes([0x80, key, 0])))
    # Note-offs before note-ons at the same tick, so a repeated key retriggers
    # rather than being cut short by its own predecessor's release.
    events.sort(key=lambda e: (e[0], e[1]))

    body = bytearray()
    body += write_vlq(0) + b"\xff\x03" + write_vlq(len(name)) + name.encode("latin1")
    body += write_vlq(0) + bytes([0xC0, program])
    previous = 0
    for tick, _, payload in events:
        body += write_vlq(tick - previous) + payload
        previous = tick
    body += write_vlq(0) + b"\xff\x2f\x00"

    header = b"MThd" + struct.pack(">IHHH", 6, 0, 1, PPQN)
    track = b"MTrk" + struct.pack(">I", len(body)) + bytes(body)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as handle:
        handle.write(header + track)


# --- helpers for writing parts as patterns ------------------------------------

def repeat(pattern, times, bar=4.0, offset=0.0):
    """Repeat a list of (beat, length, key, velocity) every `bar` beats."""
    out = []
    for n in range(times):
        for start, length, key, velocity in pattern:
            out.append((offset + start + n * bar, length, key, velocity))
    return out


def drums(pattern, times, bar=4.0):
    return repeat(pattern, times, bar)


# --- the cues -----------------------------------------------------------------
# Each is (name, bpm, {part_filename: (program, notes)}).
#
# Lengths are chosen against the beats the game already counts in frames:
# BOX_REVEAL_DELAY_FRAMES is 90 (1.5 s at 60 Hz), BANKER_OFFER_DELAY_FRAMES 150
# (2.5 s), FINAL_REVEAL_DELAY_FRAMES 120 (2 s). At 150 BPM a bar is 1.6 s, so a
# one-bar sting covers a reveal and a two-bar one covers the banker.

def cue_board():
    """The bed under the grid. Eight bars, loops, deliberately unresolved --
    it plays for most of the game and must not draw attention to itself."""
    bass = repeat([(0.0, 0.75, deg(1, G2), 96), (1.5, 0.5, deg(1, G2), 78),
                   (2.0, 0.75, deg(5, G2), 92), (3.5, 0.5, deg(7, G2), 74)], 4, 4.0)
    bass += repeat([(0.0, 0.75, deg(6, G2), 96), (1.5, 0.5, deg(6, G2), 78),
                    (2.0, 0.75, deg(4, G2), 92), (3.5, 0.5, deg(5, G2), 74)], 4, 4.0,
                   offset=16.0)
    guitar = repeat([(0.5, 0.25, deg(1), 70), (0.5, 0.25, deg(3), 70),
                     (2.5, 0.25, deg(5), 66), (2.5, 0.25, deg(7), 66)], 8, 4.0)
    kit = drums([(0.0, 0.25, KICK, 100), (1.0, 0.25, HAT, 62),
                 (2.0, 0.25, SNARE, 88), (3.0, 0.25, HAT, 62),
                 (3.5, 0.25, KICK, 78)], 8)
    return 150, {"1_bass": (BASS, bass), "2_guitar": (GUITAR, guitar),
                 "4_drums": (KIT, kit)}


def cue_banker():
    """The cutaway. Slower, and the only cue with no drums -- the phone is
    ringing over it and a backbeat would fight the thing the shot is about."""
    bass = [(0.0, 3.5, deg(1, G1), 84), (4.0, 3.5, deg(7, G1), 80),
            (8.0, 3.5, deg(6, G1), 84), (12.0, 3.5, deg(5, G1), 88)]
    trumpet = [(2.0, 1.0, deg(5, G3), 62), (6.0, 1.5, deg(4, G3), 66),
               (10.0, 1.0, deg(3, G3), 70), (13.0, 2.5, deg(2, G3), 74)]
    return 96, {"1_bass": (BASS, bass), "3_trumpet": (TRUMPET, trumpet)}


def cue_offer():
    """Under the deal/no-deal buttons. A clock, essentially: the player is
    being asked to decide and the music should say so without hurrying them."""
    bass = repeat([(0.0, 0.5, deg(1, G2), 88), (2.0, 0.5, deg(1, G2), 80)], 4, 4.0)
    kit = drums([(0.0, 0.25, HAT, 70), (1.0, 0.25, HAT, 54),
                 (2.0, 0.25, HAT, 70), (3.0, 0.25, HAT, 54)], 4)
    trumpet = [(6.0, 0.5, deg(5, G3), 58), (14.0, 0.5, deg(4, G3), 58)]
    return 132, {"1_bass": (BASS, bass), "3_trumpet": (TRUMPET, trumpet),
                 "4_drums": (KIT, kit)}


def cue_final():
    """The player's own case, opening. Two bars, rising, ending unresolved --
    the sting that follows says whether it was worth it."""
    bass = [(0.0, 1.0, deg(1, G2), 90), (1.0, 1.0, deg(2, G2), 92),
            (2.0, 1.0, deg(3, G2), 94), (3.0, 1.0, deg(4, G2), 96),
            (4.0, 2.0, deg(5, G2), 100), (6.0, 2.0, deg(5, G2), 104)]
    trumpet = [(4.0, 1.0, deg(5), 88), (5.0, 1.0, deg(6), 92),
               (6.0, 2.0, deg(7), 100)]
    kit = [(0.0, 0.25, KICK, 90), (2.0, 0.25, KICK, 94), (4.0, 0.25, KICK, 98),
           (5.0, 0.25, SNARE, 88), (6.0, 0.25, SNARE, 96), (7.0, 0.25, CRASH, 110)]
    return 150, {"1_bass": (BASS, bass), "3_trumpet": (TRUMPET, trumpet),
                 "4_drums": (KIT, kit)}


def _sting(bpm, bass, trumpet=(), guitar=(), kit=()):
    parts = {}
    if bass:
        parts["1_bass"] = (BASS, list(bass))
    if guitar:
        parts["2_guitar"] = (GUITAR, list(guitar))
    if trumpet:
        parts["3_trumpet"] = (TRUMPET, list(trumpet))
    if kit:
        parts["4_drums"] = (KIT, list(kit))
    return bpm, parts


# The reveal stings, and the reason they are the shape they are: in this game a
# revealed case is *removed* from the board, so uncovering a large amount is bad
# news and uncovering a small one is a relief. The tiers below are therefore
# inverted from the obvious reading, and that inversion is the point.
def cue_reveal_junk():
    """A joke item. Two notes falling off a table."""
    return _sting(150,
                  bass=[(0.0, 0.4, deg(3, G2), 80), (0.5, 0.9, deg(1, G2), 70)],
                  trumpet=[(0.0, 0.4, deg(3), 78), (0.5, 0.9, deg(1), 66)],
                  kit=[(0.5, 0.25, SNARE, 70), (1.0, 0.25, TOM, 84)])


def cue_reveal_good():
    """A small amount gone: good for the player. Bright, rising, over quickly."""
    return _sting(150,
                  bass=[(0.0, 0.5, deg(1, G2), 92), (1.0, 1.0, deg(5, G2), 96)],
                  trumpet=[(0.0, 0.25, deg(5), 90), (0.25, 0.25, deg(6), 94),
                           (0.5, 1.0, deg(8), 104)],
                  kit=[(0.0, 0.25, KICK, 96), (1.0, 0.25, CRASH, 92)])


def cue_reveal_fine():
    """A middling amount. One chord, no opinion."""
    return _sting(150,
                  bass=[(0.0, 1.5, deg(1, G2), 84)],
                  guitar=[(0.0, 1.25, deg(1), 72), (0.0, 1.25, deg(5), 70)],
                  kit=[(0.0, 0.25, KICK, 84)])


def cue_reveal_bad():
    """A large amount gone. Low brass, falling, and it takes its time."""
    return _sting(132,
                  bass=[(0.0, 2.0, deg(1, G1), 100), (2.0, 2.0, deg(7, G1), 96)],
                  trumpet=[(0.0, 1.5, deg(3, G3), 88), (1.5, 2.5, deg(2, G3), 96)],
                  kit=[(0.0, 0.25, KICK, 104), (2.0, 0.25, TOM, 96)])


def cue_reveal_disaster():
    """The million. Held, and the only cue that lands on the flat seventh --
    it is the note in this scale that refuses to resolve, which is the idea."""
    return _sting(120,
                  bass=[(0.0, 4.0, deg(1, G1), 108)],
                  trumpet=[(0.0, 1.0, deg(7, G3), 96), (1.0, 3.0, deg(7, G3), 108)],
                  guitar=[(0.0, 3.5, deg(7, G2), 84), (0.0, 3.5, deg(2, G3), 80)],
                  kit=[(0.0, 0.25, CRASH, 112), (0.0, 0.25, KICK, 110)])


def cue_commit():
    """The player has chosen the case they will keep. A downbeat, and the show
    begins."""
    return _sting(150,
                  bass=[(0.0, 0.5, deg(1, G2), 104), (0.5, 1.5, deg(1, G2), 96)],
                  trumpet=[(0.0, 0.5, deg(1), 96), (0.5, 0.5, deg(3), 98),
                           (1.0, 1.0, deg(5), 106)],
                  kit=[(0.0, 0.25, CRASH, 108), (0.0, 0.25, KICK, 104),
                       (1.0, 0.25, SNARE, 92)])


def cue_offer_lands():
    """The banker's number appears. Two notes, and a question mark."""
    return _sting(150,
                  bass=[(0.0, 1.0, deg(5, G2), 96)],
                  trumpet=[(0.0, 0.4, deg(5), 92), (0.5, 1.0, deg(7), 100)],
                  kit=[(0.0, 0.25, SNARE, 88)])


def cue_deal():
    """Deal accepted. It resolves -- this is the only cue in the game that
    lands cleanly on the root and stops."""
    return _sting(150,
                  bass=[(0.0, 1.0, deg(5, G2), 100), (1.0, 3.0, deg(1, G2), 104)],
                  trumpet=[(0.0, 0.5, deg(2), 92), (0.5, 0.5, deg(3), 96),
                           (1.0, 3.0, deg(1, G4), 108)],
                  kit=[(0.0, 0.25, SNARE, 96), (1.0, 0.25, CRASH, 110),
                       (1.0, 0.25, KICK, 104)])


def cue_nodeal():
    """No deal. The opposite: it climbs and does not land."""
    return _sting(150,
                  bass=[(0.0, 0.5, deg(1, G2), 100), (0.5, 0.5, deg(3, G2), 102),
                        (1.0, 2.0, deg(5, G2), 106)],
                  guitar=[(1.0, 1.75, deg(5), 92), (1.0, 1.75, deg(7), 90)],
                  kit=[(0.0, 0.25, KICK, 104), (0.5, 0.25, SNARE, 96),
                       (1.0, 0.25, CRASH, 108)])


def cue_win():
    """The player did well. Four bars, and the crowd is on its feet."""
    bass = repeat([(0.0, 0.75, deg(1, G2), 104), (1.5, 0.5, deg(1, G2), 92),
                   (2.0, 0.75, deg(5, G2), 100), (3.5, 0.5, deg(4, G2), 92)], 2, 4.0)
    trumpet = [(0.0, 0.5, deg(5), 96), (0.5, 0.5, deg(6), 98), (1.0, 1.0, deg(8), 110),
               (2.5, 0.5, deg(7), 100), (3.0, 1.0, deg(8), 108),
               (4.0, 0.5, deg(5), 98), (4.5, 0.5, deg(8), 104), (5.0, 3.0, deg(12), 112)]
    kit = drums([(0.0, 0.25, KICK, 104), (1.0, 0.25, SNARE, 96),
                 (2.0, 0.25, KICK, 100), (3.0, 0.25, SNARE, 100),
                 (3.5, 0.25, HAT, 70)], 2)
    kit.append((0.0, 0.25, CRASH, 112))
    return 150, {"1_bass": (BASS, bass), "3_trumpet": (TRUMPET, trumpet),
                 "4_drums": (KIT, kit)}


def cue_lose():
    """The banker won this one. Same length, same instruments, everything
    falling instead of rising, and slower."""
    bass = [(0.0, 1.5, deg(1, G2), 88), (2.0, 1.5, deg(7, G1), 84),
            (4.0, 1.5, deg(6, G1), 80), (6.0, 2.0, deg(5, G1), 76)]
    trumpet = [(0.0, 1.0, deg(3), 80), (1.5, 1.0, deg(2), 76),
               (4.0, 1.0, deg(2), 72), (5.5, 2.5, deg(1), 68)]
    kit = [(0.0, 0.25, KICK, 84), (4.0, 0.25, TOM, 76), (6.0, 0.25, KICK, 72)]
    return 112, {"1_bass": (BASS, bass), "3_trumpet": (TRUMPET, trumpet),
                 "4_drums": (KIT, kit)}


CUES = {
    "board": cue_board,
    "banker": cue_banker,
    "offer": cue_offer,
    "final": cue_final,
    "reveal_junk": cue_reveal_junk,
    "reveal_good": cue_reveal_good,
    "reveal_fine": cue_reveal_fine,
    "reveal_bad": cue_reveal_bad,
    "reveal_disaster": cue_reveal_disaster,
    "commit": cue_commit,
    "offer_lands": cue_offer_lands,
    "deal": cue_deal,
    "nodeal": cue_nodeal,
    "win": cue_win,
    "lose": cue_lose,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", default="assets/music", help="music directory")
    parser.add_argument("--only", action="append", help="write only these cues")
    args = parser.parse_args()

    wanted = args.only or sorted(CUES)
    for name in wanted:
        if name not in CUES:
            raise SystemExit(f"no such cue: {name} (have {', '.join(sorted(CUES))})")
        bpm, parts = CUES[name]()
        directory = os.path.join(args.out, name)
        os.makedirs(directory, exist_ok=True)
        with open(os.path.join(directory, "bpm.txt"), "w") as handle:
            handle.write(f"{bpm}\n")
        beats = 0.0
        for filename, (program, notes) in sorted(parts.items()):
            label = filename.split("_", 1)[1]
            write_part(os.path.join(directory, filename + ".mid"), label, program, notes)
            beats = max(beats, max((s + l for s, l, _, _ in notes), default=0.0))
        print(f"  {name:<16} {bpm:>3} BPM  {beats / 4:5.2f} bars  "
              f"{beats * 60 / bpm:5.2f}s  parts: {', '.join(sorted(parts))}")


if __name__ == "__main__":
    main()
