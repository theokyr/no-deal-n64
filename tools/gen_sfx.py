#!/usr/bin/env python3
"""Synthesise the game's placeholder sound effects.

Twelve mono samples covering about thirty cues, because most of the variety
comes from playing one sample at different pitches rather than from having more
samples -- which is how a 1996 console affords sound at all, and what
mixer_ch_set_freq is for. See docs/v2-audio.md section 2.

These are stand-ins in the sense that nobody recorded them; they are synthesised
from noise, sines and envelopes here so the game has a complete sound design to
be built and judged against. Replace any one of them by dropping a mono WAV of
the same name into assets/sfx/ and never running this again -- the Makefile
converts whatever is there.

    tools/gen_sfx.py --out assets/sfx

Everything is written at 22050 Hz, which is the rate the Makefile converts at,
so no resampling happens on the way into the ROM.
"""

import argparse
import math
import os
import random
import struct

RATE = 22050


def envelope(n, total, attack, decay, sustain=0.0, release=None):
    """A four-stage envelope evaluated at sample `n`, all times in samples."""
    if n < attack:
        return n / attack if attack else 1.0
    if n < attack + decay:
        t = (n - attack) / decay
        return 1.0 + (sustain - 1.0) * t
    if release is None:
        return sustain
    held = total - release
    if n < held:
        return sustain
    t = (n - held) / release
    return sustain * max(0.0, 1.0 - t)


def one_pole(samples, cutoff):
    """A cheap low-pass, which is what turns white noise into something with a
    body rather than a hiss."""
    alpha = math.exp(-2.0 * math.pi * cutoff / RATE)
    out = []
    previous = 0.0
    for value in samples:
        previous = value * (1.0 - alpha) + previous * alpha
        out.append(previous)
    return out


def noise(count, seed):
    rng = random.Random(seed)
    return [rng.uniform(-1.0, 1.0) for _ in range(count)]


def tone(count, frequency, harmonics=(1.0,), sweep=1.0):
    """A sum of harmonics, optionally sweeping to `sweep` x the start pitch."""
    out = []
    phase = 0.0
    for n in range(count):
        t = n / count
        f = frequency * (1.0 + (sweep - 1.0) * t)
        phase += 2.0 * math.pi * f / RATE
        value = 0.0
        for index, amplitude in enumerate(harmonics, start=1):
            value += amplitude * math.sin(phase * index)
        out.append(value)
    return out


def mix(*layers):
    length = max(len(layer) for layer in layers)
    out = [0.0] * length
    for layer in layers:
        for i, value in enumerate(layer):
            out[i] += value
    return out


def normalise(samples, peak=0.86):
    high = max((abs(v) for v in samples), default=0.0)
    if high <= 0.0:
        return samples
    scale = peak / high
    return [v * scale for v in samples]


def fade_edges(samples, ms=3.0):
    """Zero the first and last few milliseconds. A sample that starts or ends
    on a non-zero value clicks, and at these lengths a click is most of what
    you hear."""
    n = max(1, int(RATE * ms / 1000.0))
    n = min(n, len(samples) // 2)
    for i in range(n):
        samples[i] *= i / n
        samples[-1 - i] *= i / n
    return samples


def write_wav(path, samples):
    data = b"".join(struct.pack("<h", int(max(-32768, min(32767, v * 32767))))
                    for v in samples)
    header = (b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE"
              + b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, RATE, RATE * 2, 2, 16)
              + b"data" + struct.pack("<I", len(data)))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as handle:
        handle.write(header + data)
    return len(data)


def seconds(value):
    return int(RATE * value)


# --- the bank -----------------------------------------------------------------
# Each entry is short on purpose. A sample's length is ROM the game pays for
# every time it streams, and pitch does the work that extra recordings would.

def sfx_tick():
    """Cursor movement. Twenty milliseconds of filtered noise and nothing else;
    at three different pitches it covers the grid, the menu and the board."""
    n = seconds(0.02)
    body = one_pole(noise(n, 1), 5200)
    return [v * envelope(i, n, 1, n * 0.9, 0.0) for i, v in enumerate(body)]


def sfx_blip():
    """Confirm. A short bright tone with a little bend in it."""
    n = seconds(0.06)
    body = tone(n, 880, (1.0, 0.35, 0.12), sweep=1.18)
    return [v * envelope(i, n, seconds(0.002), n * 0.98, 0.0) for i, v in enumerate(body)]


def sfx_thunk():
    """Back, and (doubled and lower) a rejected action. Wood, not metal."""
    n = seconds(0.08)
    body = mix(tone(n, 190, (1.0, 0.5, 0.2), sweep=0.72),
               [v * 0.25 for v in one_pole(noise(n, 7), 900)])
    return [v * envelope(i, n, seconds(0.001), n * 0.9, 0.0) for i, v in enumerate(body)]


def sfx_latch():
    """A case being unlatched, and a button dome being pressed. Two transients
    close together, which is what a mechanism sounds like."""
    n = seconds(0.12)
    click = one_pole(noise(n, 3), 7000)
    body = [v * envelope(i, n, 1, seconds(0.012), 0.0) for i, v in enumerate(click)]
    second = seconds(0.03)
    for i in range(n - second):
        body[second + i] += click[i] * envelope(i, n, 1, seconds(0.02), 0.0) * 0.7
    ring = tone(n, 2400, (1.0, 0.4), sweep=0.9)
    return mix(body, [v * envelope(i, n, seconds(0.001), n * 0.8, 0.0) * 0.18
                      for i, v in enumerate(ring)])


def sfx_hinge():
    """A lid falling open. Filtered noise swept downwards, which reads as
    something heavy moving through air."""
    n = seconds(0.40)
    body = one_pole(noise(n, 11), 2400)
    out = []
    for i, v in enumerate(body):
        t = i / n
        out.append(v * (1.0 - 0.75 * t) * envelope(i, n, seconds(0.03), n * 0.95, 0.0))
    return out


def sfx_pop():
    """The prize coming out behind the flash. Bright, rising, gone quickly."""
    n = seconds(0.20)
    body = mix(tone(n, 520, (1.0, 0.5, 0.25, 0.12), sweep=2.6),
               [v * 0.3 for v in one_pole(noise(n, 13), 6000)])
    return [v * envelope(i, n, seconds(0.003), n * 0.9, 0.0) for i, v in enumerate(body)]


def sfx_strike():
    """A value struck off the board. Dull, final, no ring."""
    n = seconds(0.15)
    body = mix(tone(n, 320, (1.0, 0.3), sweep=0.6),
               [v * 0.45 for v in one_pole(noise(n, 17), 1600)])
    return [v * envelope(i, n, 1, n * 0.7, 0.0) for i, v in enumerate(body)]


def sfx_ring():
    """The banker's telephone, as one loopable second. An old bell is two
    tones a fifth apart, trilled -- which is why it carries over a studio."""
    n = seconds(1.0)
    trill = []
    for i in range(n):
        t = i / RATE
        gate = 1.0 if (int(t * 20) % 2 == 0) else 0.25
        gate *= 1.0 if (t % 1.0) < 0.62 else 0.0
        trill.append(gate)
    body = mix(tone(n, 1050, (1.0, 0.5, 0.2)), tone(n, 1575, (0.6, 0.3)))
    return [v * trill[i] for i, v in enumerate(body)]


def sfx_room():
    """Studio tone: a room with people in it who are not currently reacting.
    Four seconds, looped forever, and deliberately almost nothing."""
    n = seconds(4.0)
    body = one_pole(noise(n, 23), 420)
    murmur = one_pole(noise(n, 29), 90)
    out = []
    for i in range(n):
        # A slow wander, so a four-second loop does not announce its own seam.
        wander = 1.0 + 0.25 * math.sin(2.0 * math.pi * i / n)
        out.append((body[i] * 0.5 + murmur[i] * 1.4) * wander)
    return out


def _crowd(n, seed, brightness, shape):
    """Many voices at once is filtered noise with a shaped envelope; the
    difference between a gasp and a cheer is entirely in that shape."""
    layers = [one_pole(noise(n, seed + k), brightness * (0.7 + 0.3 * k)) for k in range(3)]
    body = mix(*layers)
    return [v * shape(i / n) for i, v in enumerate(body)]


def sfx_gasp():
    """An intake of breath: fast in, held, falling away."""
    n = seconds(0.9)
    return _crowd(n, 31, 1100,
                  lambda t: min(1.0, t * 12.0) * (1.0 - t) ** 0.8)


def sfx_cheer():
    """The opposite shape, and brighter: it swells and sustains."""
    n = seconds(1.4)
    return _crowd(n, 41, 2100,
                  lambda t: (min(1.0, t * 5.0) ** 0.6) * (1.0 - t * 0.55))


def sfx_applause():
    """Three seconds, looped. Individual claps are transients on top of the
    wash, and without them it is just noise."""
    n = seconds(3.0)
    wash = _crowd(n, 53, 2600, lambda t: 0.55)
    rng = random.Random(59)
    for _ in range(240):
        at = rng.randrange(0, n - 400)
        gain = rng.uniform(0.25, 0.8)
        clap = one_pole(noise(300, rng.randrange(1 << 30)), 5200)
        for i, v in enumerate(clap):
            wash[at + i] += v * gain * (1.0 - i / len(clap)) ** 2
    return wash


# Each effect, and how loud it should be relative to a full-scale transient.
#
# Normalising everything to the same peak is wrong, and wrong in a way that is
# inaudible until it plays on a television: a transient at full scale is a
# click, while four seconds of noise at full scale looping from boot is a wall
# of static that drowns the game. Level belongs in the asset rather than in the
# mix, so that what a sound *is* can be judged by looking at it.
#
# The rule of thumb these follow: something you are meant to notice sits near
# the top, something you are meant to feel sits far below it, and room tone
# sits where you would not notice its absence for several seconds.
BANK = {
    "tick":     (sfx_tick, 0.80),
    "blip":     (sfx_blip, 0.85),
    "thunk":    (sfx_thunk, 0.85),
    "latch":    (sfx_latch, 0.90),
    "hinge":    (sfx_hinge, 0.55),
    "pop":      (sfx_pop, 0.85),
    "strike":   (sfx_strike, 0.70),
    "ring":     (sfx_ring, 0.55),
    "gasp":     (sfx_gasp, 0.40),
    "cheer":    (sfx_cheer, 0.40),
    "applause": (sfx_applause, 0.30),
    # A crowd that is not reacting. Two orders of magnitude below a click, and
    # still the only sound in the game that never stops.
    "room":     (sfx_room, 0.035),
}

# VADPCM stores sixteen samples in nine bytes at the default four bits, so a
# sample's ROM cost is its length in samples times nine sixteenths.
VADPCM_BYTES_PER_SAMPLE = 9.0 / 16.0


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", default="assets/sfx")
    parser.add_argument("--only", action="append")
    args = parser.parse_args()

    total = 0
    for name in (args.only or sorted(BANK)):
        if name not in BANK:
            raise SystemExit(f"no such effect: {name} (have {', '.join(sorted(BANK))})")
        generate, level = BANK[name]
        samples = fade_edges(normalise(generate(), peak=0.94 * level))
        path = os.path.join(args.out, name + ".wav")
        write_wav(path, samples)
        rom = len(samples) * VADPCM_BYTES_PER_SAMPLE
        total += rom
        rms = math.sqrt(sum(v * v for v in samples) / max(1, len(samples)))
        print(f"  {name:<10} {len(samples) / RATE:5.2f}s  {rom / 1024:6.1f} KB in ROM  "
              f"peak {20 * math.log10(max(abs(v) for v in samples) + 1e-9):6.1f} dB  "
              f"rms {20 * math.log10(rms + 1e-9):6.1f} dB")
    print(f"  {'total':<10} {'':5}   {total / 1024:6.1f} KB")


if __name__ == "__main__":
    main()
