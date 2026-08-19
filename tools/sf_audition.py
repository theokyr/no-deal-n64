#!/usr/bin/env python3
"""Audition SoundFont banks against the game's own music, and price each one.

Choosing the instrument bank is the one audio decision that is simultaneously
an artistic choice and a ROM budget, and the two pull in opposite directions: a
full General MIDI bank is a megabyte, a hand-built one is tens of kilobytes.
There is also a third axis that is easy to miss -- SF64 silently drops SoundFont
filters, modulation envelopes and both LFOs, so a bank can sound right on the
desktop and flat on the console. See docs/v2-audio.md section 8.

So this renders each candidate bank three ways at once:

  * an MP3 you can actually listen to (via fluidsynth),
  * the size of the .sf64 it would become AFTER being trimmed to the instruments
    this music actually plays -- which is the only size that matters, and is
    often thirty times smaller than the bank you downloaded,
  * how many instruments in it lean on features SF64 will discard,
  * and how many of the instruments the music needs it actually has -- because a
    drum-only bank trims to fifteen kilobytes and would otherwise top the table
    while being unable to play the song at all.

A bank that covers only part of the music is not useless: `sf_subset.py --bank`
takes several sources and gives each instrument to the first bank that has it,
so a good drum kit and a good brass section can come from different places.

    tools/sf_audition.py --out /tmp/auditions \
        --song assets/music/menu_warmup.mid --song assets/music/menu_main.mid:2 \
        banks/*.sf2

`--song FILE:N` repeats that file N times, so warmup + theme + theme plays the
segue and the loop point in one listen.

Needs fluidsynth and ffmpeg on PATH, plus libdragon's audioconv64. Nothing here
is part of the ROM build; it is a listening tool.
"""

import argparse
import os
import re
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mid_merge import read_smf, build_track, write_vlq        # noqa: E402
from sf_subset import scan_music, subset, presets_in, PERCUSSION_BANK   # noqa: E402

END_OF_TRACK = 0x2F
UNSUPPORTED = re.compile(r"SF2 ignoring unsupported ([^(]+)\((\d+) instruments?\)")


def find_audioconv():
    for prefix in [os.environ.get("N64_INST"), "~/.local/n64_inst", "~/n64_inst",
                   "/opt/libdragon", "/opt/n64_inst", "/usr/local/n64_inst",
                   "/n64_toolchain"]:
        if not prefix:
            continue
        path = os.path.join(os.path.expanduser(prefix), "bin", "audioconv64")
        if os.path.isfile(path):
            return path
    return None


def concat(songs, out_path):
    """Concatenate (path, repeats) into one SMF, laying each at the next bar."""
    division = None
    events = []
    tempo = None
    cursor = 0

    for path, repeats in songs:
        part_division, part_events = read_smf(path)
        if division is None:
            division = part_division
        elif part_division != division:
            raise SystemExit(f"{path}: PPQN {part_division} differs from {division}")

        # Drop each source's end-of-track: kept mid-stream, strict readers stop
        # at the first one and the rest of the file is silently discarded.
        body = [(t, s, p) for (t, s, p) in part_events
                if not (s == 0xFF and p[0] == END_OF_TRACK)]
        for (t, s, p) in body:
            if s == 0xFF and p[0] == 0x51 and tempo is None:
                tempo = p

        length = max((t for t, _, _ in body), default=0)
        bar = division * 4
        length = ((length + bar - 1) // bar) * bar          # round up to a bar

        for _ in range(repeats):
            events += [(t + cursor, s, p) for (t, s, p) in body
                       if not (s == 0xFF and p[0] == 0x51)]
            cursor += length

    if tempo is None:
        raise SystemExit("no Set Tempo in any input; run `make songs` first")

    events.sort(key=lambda e: e[0])
    header = b"MThd" + struct.pack(">IHHH", 6, 1, 2, division)
    with open(out_path, "wb") as handle:
        handle.write(header + build_track([(0, 0xFF, tempo)]) + build_track(events))
    return division, cursor


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("banks", nargs="+", help=".sf2 files to audition")
    parser.add_argument("--song", action="append", required=True, metavar="FILE[:N]",
                        help="merged .mid to play, optionally repeated N times")
    parser.add_argument("--out", default="auditions", help="directory for the MP3s")
    parser.add_argument("--rate", type=int, default=44100)
    parser.add_argument("--keep-wav", action="store_true")
    args = parser.parse_args()

    songs = []
    for spec in args.song:
        path, _, repeats = spec.partition(":")
        songs.append((path, int(repeats) if repeats else 1))
        if not os.path.isfile(path):
            raise SystemExit(f"{path}: no such file")

    os.makedirs(args.out, exist_ok=True)
    reference = os.path.join(args.out, "_audition.mid")
    division, ticks = concat(songs, reference)
    print(f"audition sequence: {ticks / division / 4:.0f} bars from "
          f"{len(songs)} song(s) -> {reference}\n")

    wanted = scan_music([path for path, _ in songs])
    audioconv = find_audioconv()
    if not audioconv:
        print("warning: audioconv64 not found; sizes and SF64 warnings unavailable\n")

    rows = []
    for bank in args.banks:
        name = os.path.splitext(os.path.basename(bank))[0]
        safe = re.sub(r"[^A-Za-z0-9._-]", "_", name)
        wav = os.path.join(args.out, safe + ".wav")
        mp3 = os.path.join(args.out, safe + ".mp3")

        render = subprocess.run(
            ["fluidsynth", "-ni", "-F", wav, "-r", str(args.rate), bank, reference],
            capture_output=True, text=True)
        if render.returncode != 0 or not os.path.isfile(wav):
            print(f"  {name}: fluidsynth failed -- {render.stderr.strip()[:120]}")
            continue
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-i", wav, "-b:a", "192k", mp3],
                       check=True)
        if not args.keep_wav:
            os.remove(wav)

        # Price the bank as it would actually ship: trimmed to the presets and
        # percussion keys this music sounds, then converted. A bank is chosen on
        # what it costs us, not on what its author packed into it.
        sf64_size = None
        dropped = []
        if audioconv:
            work = os.path.join(args.out, "_sf64")
            os.makedirs(work, exist_ok=True)
            trimmed = os.path.join(work, safe + ".trim.sf2")
            try:
                with open(trimmed, "wb") as handle:
                    handle.write(subset(open(bank, "rb").read(), wanted, verbose=False))
            except SystemExit as problem:
                print(f"  {name}: cannot trim ({problem}); pricing the whole bank")
                trimmed = bank

            convert = subprocess.run([audioconv, "-v", "-o", work, trimmed],
                                     capture_output=True, text=True)
            output = convert.stdout + convert.stderr
            for feature, count in UNSUPPORTED.findall(output):
                dropped.append((feature.strip(), int(count)))
            produced = os.path.join(
                work, os.path.splitext(os.path.basename(trimmed))[0] + ".sf64")
            if os.path.isfile(produced):
                sf64_size = os.path.getsize(produced)
                os.remove(produced)
            if trimmed != bank and os.path.isfile(trimmed):
                os.remove(trimmed)

        try:
            have = presets_in(open(bank, "rb").read())
        except SystemExit:
            have = {}
        covered = sum(1 for key in wanted
                      if key in have or (key[0] == PERCUSSION_BANK
                                         and any(b == PERCUSSION_BANK for b, _ in have)))
        missing = sorted(k for k in wanted
                         if k not in have and not (k[0] == PERCUSSION_BANK
                                                   and any(b == PERCUSSION_BANK for b, _ in have)))
        rows.append((name, os.path.getsize(bank), sf64_size, dropped, mp3, covered, missing))

    if not rows:
        return

    total = len(wanted)
    complete = [r for r in rows if r[5] == total]
    partial = [r for r in rows if r[5] < total]

    def table(group, heading):
        if not group:
            return
        print(f"\n{heading}")
        print(f"{'bank':<32} {'sf2':>10} {'ROM, trimmed':>13}  {'has':>5}   dropped by SF64")
        print("-" * 96)
        for name, sf2_size, sf64_size, dropped, _, covered, _missing in \
                sorted(group, key=lambda r: r[2] or 0):
            size = "-" if sf64_size is None else f"{sf64_size / 1024:,.0f} KiB"
            summary = ", ".join(f"{f} x{c}" for f, c in dropped) or "nothing"
            print(f"{name[:32]:<32} {sf2_size / 1024:>7,.0f} KiB {size:>12}  "
                  f"{covered}/{total:<3}   {summary[:38]}")

    table(complete, "PLAYS THE WHOLE SONG -- pick one of these, on sound:")
    table(partial, "PARTIAL -- usable as ingredients, listed with what they bring:")
    for name, _, _, _, _, covered, missing in sorted(partial, key=lambda r: -r[5]):
        if covered:
            print(f"    {name}: supplies "
                  + ", ".join("percussion" if b == PERCUSSION_BANK else f"program {p}"
                              for (b, p) in sorted(set(wanted) - set(missing))))
    print(f"\n{len(rows)} MP3s in {args.out}/ -- listen to them.")
    print("Sizes are after trimming to the instruments this music plays, so a large\n"
          "source bank is not a reason to reject one. Pick on sound, then mix:\n"
          "  tools/sf_subset.py --bank <kit>.sf2 --bank <melodic>.sf2 --out ... *.mid")


if __name__ == "__main__":
    main()
