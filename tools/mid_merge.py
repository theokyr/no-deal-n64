#!/usr/bin/env python3
"""Merge Ableton's per-part MIDI clip exports into one Standard MIDI File.

Ableton exports one file per clip: format 0, one track, every part on MIDI
channel 0, and -- the part that silently breaks everything downstream -- with
no Set Tempo event at all. audioconv64 keeps Set Tempo and drops every other
meta event, so a merged file without one plays at the MID64 default tempo
rather than at the tempo it was written at.

So this script does three things a plain concatenation would not:

  * puts each part on its own MIDI channel, because sixteen parts stacked on
    channel 0 would share one program and one pitch bend;
  * sends anything that looks like a drum part to channel 9, which is where
    General MIDI keeps percussion and where SF64_MODE_GM1 looks for bank 128;
  * writes the tempo, from --bpm, into a leading conductor track.

Output is a format 1 file, which is what audioconv64's mid_convert accepts
(format 0 and 1, tick timing only -- see docs/v2-audio.md).

    tools/mid_merge.py --bpm 150 -o assets/music/menu_main.mid \
        assets/music/menu_main/*.mid
"""

import argparse
import os
import re
import struct
import sys

# General MIDI keeps percussion on channel 10, which is index 9. A drum part
# put anywhere else plays as whatever melodic instrument that channel holds,
# so the kick becomes a bass note rather than a kick.
DRUM_CHANNEL = 9
DRUM_NAME = re.compile(r"drum|perc|kit", re.IGNORECASE)


def read_vlq(data, i):
    value = 0
    while True:
        byte = data[i]
        i += 1
        value = (value << 7) | (byte & 0x7F)
        if not byte & 0x80:
            return value, i


def write_vlq(value):
    out = bytearray([value & 0x7F])
    value >>= 7
    while value:
        out.insert(0, (value & 0x7F) | 0x80)
        value >>= 7
    return bytes(out)


def read_smf(path):
    """Return (division, [(tick, status, payload), ...]) for a one-track SMF."""
    data = open(path, "rb").read()
    if data[:4] != b"MThd":
        raise SystemExit(f"{path}: not a MIDI file")
    header_len, = struct.unpack(">I", data[4:8])
    fmt, num_tracks, division = struct.unpack(">HHH", data[8:14])
    if division & 0x8000:
        raise SystemExit(f"{path}: SMPTE timing; audioconv64 needs tick timing")
    i = 8 + header_len

    events = []
    for _ in range(num_tracks):
        if data[i:i + 4] != b"MTrk":
            raise SystemExit(f"{path}: expected MTrk at byte {i}")
        length, = struct.unpack(">I", data[i + 4:i + 8])
        chunk = data[i + 8:i + 8 + length]
        i += 8 + length

        tick = 0
        j = 0
        running = None
        while j < len(chunk):
            delta, j = read_vlq(chunk, j)
            tick += delta
            status = chunk[j]
            if status < 0x80:          # running status: reuse the last one
                status = running
            else:
                j += 1
            if status == 0xFF:
                meta = chunk[j]
                j += 1
                length_, j = read_vlq(chunk, j)
                events.append((tick, 0xFF, bytes([meta]) + write_vlq(length_)
                               + chunk[j:j + length_]))
                j += length_
            elif status in (0xF0, 0xF7):
                length_, j = read_vlq(chunk, j)
                j += length_           # SysEx is dropped by mid_convert anyway
            else:
                running = status
                size = 1 if (status & 0xF0) in (0xC0, 0xD0) else 2
                events.append((tick, status, chunk[j:j + size]))
                j += size
    return division, events


def build_track(events):
    """Serialise (tick, status, payload) events into an MTrk chunk."""
    out = bytearray()
    previous = 0
    for tick, status, payload in events:
        out += write_vlq(tick - previous)
        previous = tick
        out += bytes([status]) + payload
    out += write_vlq(0) + b"\xff\x2f\x00"          # end of track
    return b"MTrk" + struct.pack(">I", len(out)) + bytes(out)


def part_name(path, events):
    """The track name Ableton wrote, falling back to the filename."""
    for _, status, payload in events:
        if status == 0xFF and payload[0] == 0x03:
            length, i = read_vlq(payload, 1)
            return payload[i:i + length].decode("latin1", "replace")
    return os.path.splitext(os.path.basename(path))[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("parts", nargs="+", help="per-part .mid files, in play order")
    parser.add_argument("-o", "--out", required=True, help="merged .mid to write")
    parser.add_argument("--bpm", type=float, required=True,
                        help="tempo to write; Ableton's clip export carries none")
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()

    division = None
    channel_parts = []
    next_channel = 0

    for path in args.parts:
        part_division, events = read_smf(path)
        if division is None:
            division = part_division
        elif part_division != division:
            raise SystemExit(
                f"{path}: PPQN {part_division} differs from {division}; "
                "export every part from the same Live set")

        name = part_name(path, events)
        if DRUM_NAME.search(name) or DRUM_NAME.search(os.path.basename(path)):
            channel = DRUM_CHANNEL
        else:
            if next_channel == DRUM_CHANNEL:
                next_channel += 1
            if next_channel > 15:
                raise SystemExit("more than fifteen melodic parts; MIDI has sixteen channels")
            channel = next_channel
            next_channel += 1

        # Rewrite every channel message onto this part's channel, and keep the
        # track name so the merged file is still readable in a DAW. Everything
        # else -- time signature, markers, Ableton's own meta events -- is
        # dropped, because mid_convert keeps only Set Tempo anyway.
        rewritten = []
        program = None
        notes = 0
        for tick, status, payload in events:
            if status == 0xFF:
                if payload[0] == 0x03:
                    rewritten.append((tick, status, payload))
                continue
            high = status & 0xF0
            if high == 0xC0:
                program = payload[0]
            if high == 0x90 and len(payload) > 1 and payload[1] > 0:
                notes += 1
            rewritten.append((tick, high | channel, payload))

        channel_parts.append((name, channel, program, notes, rewritten))

    # The conductor track. mid_convert keeps Set Tempo and drops the rest, so
    # this is the only meta event that survives into the MID64.
    us_per_quarter = int(round(60_000_000 / args.bpm))
    conductor = [(0, 0xFF, bytes([0x51]) + write_vlq(3)
                  + struct.pack(">I", us_per_quarter)[1:])]

    tracks = [build_track(conductor)]
    for _, _, _, _, events in channel_parts:
        tracks.append(build_track(sorted(events, key=lambda e: e[0])))

    header = b"MThd" + struct.pack(">IHHH", 6, 1, len(tracks), division)
    os.makedirs(os.path.dirname(os.path.abspath(args.out)) or ".", exist_ok=True)
    with open(args.out, "wb") as handle:
        handle.write(header + b"".join(tracks))

    if not args.quiet:
        last = max((tick for _, _, _, _, ev in channel_parts for tick, _, _ in ev),
                   default=0)
        bars = last / division / 4
        print(f"{args.out}: {len(channel_parts)} parts, {args.bpm:g} BPM, "
              f"PPQN {division}, {bars:.2f} bars, {last / division * 60 / args.bpm:.2f}s")
        for name, channel, program, notes, _ in channel_parts:
            tag = " (GM percussion)" if channel == DRUM_CHANNEL else ""
            program_text = "none" if program is None else str(program)
            print(f"    ch{channel:<2}{tag:<17} program {program_text:<4} "
                  f"{notes:4d} notes  {name}")


if __name__ == "__main__":
    main()
