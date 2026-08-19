#!/usr/bin/env python3
"""Cut a SoundFont down to only what the game's music actually plays.

A General MIDI bank carries 128 melodic instruments and a drum kit for every
style, and converts to megabytes of SF64. Our music uses four instruments and
five drums. Everything else is ROM we would pay for and never hear.

So this reads the merged MIDI files, works out which (bank, program) presets are
sounded and which percussion keys are struck, and writes a new .sf2 holding only
those -- with every index table rebuilt and every sample offset remapped, so the
result is an ordinary SoundFont that any tool can open.

That inverts the usual advice about picking a bank. Size stops being a reason to
reject one, because a 30 MB bank and a 3 MB bank both come out the same size:
whatever the four instruments in them happen to weigh. Choose on sound.

    tools/sf_subset.py --out assets/music/nodeal.sf2 \
        --bank assets/music/banks/whatever.sf2 assets/music/*.mid

Percussion is where most of the saving is: a GM drum kit is fifty-odd samples
across the keyboard and the menu theme hits five of them, so its instrument
zones are filtered by key range as well.

`--bank` may be given more than once, and then each instrument comes from the
first bank that has it. That is how a drum-kit-only bank becomes useful: put it
first and it supplies the kit, while a General MIDI bank behind it supplies the
melodic parts. The result is one ordinary SoundFont assembled from several.

A source may also be restricted to particular instruments by suffixing it with a
comma-separated list of `drums` or GM program numbers, which is how a bank gets
used for one thing and one thing only:

    tools/sf_subset.py --out nodeal.sf2 \
        --bank chaos.sf2:drums --bank awe.sf2:56 --bank jns.sf2 assets/music/*.mid

reads as "drums from chaos, trumpet from awe, everything else from jns".
Restricting a source to `drums` also lets it lend its kit from wherever it filed
it, which several standalone drum banks need because they use an ordinary
melodic preset rather than bank 128.
"""

import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mid_merge import read_smf                                 # noqa: E402

# SoundFont generator operators we have to understand. Everything else is copied
# through untouched -- we are re-indexing a bank, not interpreting one.
GEN_INSTRUMENT = 41      # in a preset zone: which instrument this zone plays
GEN_SAMPLE_ID = 53       # in an instrument zone: which sample this zone plays
GEN_KEY_RANGE = 43       # lo/hi MIDI key, one byte each

PERCUSSION_BANK = 128    # where General MIDI keeps drum kits
DRUM_CHANNEL = 9

# Record sizes from the SoundFont 2 specification. Each of these tables ends
# with a terminal record that exists only to bound the previous one's span.
PHDR, PBAG, PMOD, PGEN = 38, 4, 10, 4
INST, IBAG, IMOD, IGEN = 22, 4, 10, 4
SHDR = 46

SAMPLE_PADDING = 46      # zero sample points required after each sample

# Samples whose loop is shorter than this are never resampled. A short loop is a
# single cycle of a waveform, so its *length is its pitch* -- and resampling can
# only land the new loop points on whole samples, which detunes it. The trumpet
# in this game loops over twenty samples: a one-sample error there is 84 cents,
# most of a semitone, and it is audible immediately. Those samples are also the
# small ones, so refusing to touch them costs almost nothing in ROM; the savings
# are all in the drums, which loop over thousands of samples and do not care.
LOOP_PITCH_SAMPLES = 2048


# --- reading -----------------------------------------------------------------

def read_riff(data):
    """Return {chunk_id: bytes} for the pdta/sdta/INFO chunks of an .sf2."""
    if data[:4] != b"RIFF" or data[8:12] != b"sfbk":
        raise SystemExit("not a SoundFont: expected a RIFF/sfbk header")
    chunks = {}
    info = []
    i = 12
    while i < len(data) - 8:
        cid = data[i:i + 4]
        size, = struct.unpack("<I", data[i + 4:i + 8])
        if cid == b"LIST":
            list_type = data[i + 8:i + 12]
            j = i + 12
            end = i + 8 + size
            while j < end - 8:
                sub = data[j:j + 4]
                sub_size, = struct.unpack("<I", data[j + 4:j + 8])
                body = data[j + 8:j + 8 + sub_size]
                if list_type == b"INFO":
                    info.append((sub, body))
                else:
                    chunks[sub] = body
                j += 8 + sub_size + (sub_size & 1)
        i += 8 + size + (size & 1)
    return chunks, info


def records(blob, size):
    return [blob[i:i + size] for i in range(0, len(blob) - len(blob) % size, size)]


def gens(blob):
    return [struct.unpack("<HH", blob[i:i + 4]) for i in range(0, len(blob), 4)]


def zone_span(bags, index, next_index, field):
    """The [start, end) generator or modulator span of one preset/instrument."""
    return (struct.unpack("<HH", bags[index])[field],
            struct.unpack("<HH", bags[next_index])[field])


# --- what the music asks for -------------------------------------------------

def scan_music(paths):
    """{(bank, program): set of keys} across every MIDI file given."""
    used = {}
    for path in paths:
        _, events = read_smf(path)
        program = {ch: 0 for ch in range(16)}
        bank = {ch: (PERCUSSION_BANK if ch == DRUM_CHANNEL else 0) for ch in range(16)}
        pending_msb = {}
        for _, status, payload in sorted(events, key=lambda e: e[0]):
            if status == 0xFF:
                continue
            high, channel = status & 0xF0, status & 0x0F
            if high == 0xB0 and payload[0] in (0, 32):        # bank select
                if payload[0] == 0:
                    pending_msb[channel] = payload[1]
                elif channel != DRUM_CHANNEL:
                    bank[channel] = (pending_msb.get(channel, 0) << 7) | payload[1]
            elif high == 0xC0:
                program[channel] = payload[0]
            elif high == 0x90 and len(payload) > 1 and payload[1] > 0:
                used.setdefault((bank[channel], program[channel]), set()).add(payload[0])
    return used


# --- writing -----------------------------------------------------------------

def chunk(cid, body):
    out = cid + struct.pack("<I", len(body)) + body
    return out + b"\0" if len(body) & 1 else out


def resample(pcm, ratio):
    """Linearly resample signed 16-bit mono PCM by `ratio` output/input frames.

    Linear is the right amount of effort here: the mixer resamples again on the
    RSP at playback, and every note is pitch-shifted anyway, so a better kernel
    would be polishing something that gets re-interpolated a moment later.
    """
    count = len(pcm) // 2
    out_count = max(1, int(count * ratio))
    source = struct.unpack(f"<{count}h", pcm[:count * 2])
    out = []
    step = count / out_count
    position = 0.0
    for _ in range(out_count):
        index = int(position)
        if index + 1 < count:
            fraction = position - index
            value = source[index] + (source[index + 1] - source[index]) * fraction
        else:
            value = source[count - 1]
        out.append(int(max(-32768, min(32767, value))))
        position += step
    return struct.pack(f"<{len(out)}h", *out), out_count


def subset(sf2_bytes, wanted, keep_all_keys=False, verbose=True, lend_kit=False,
           resample_hz=0, max_layers=0):
    chunks, info = read_riff(sf2_bytes)
    for required in (b"phdr", b"pbag", b"pgen", b"inst", b"ibag", b"igen", b"shdr", b"smpl"):
        if required not in chunks:
            raise SystemExit(f"SoundFont has no {required.decode()} chunk")

    phdr = records(chunks[b"phdr"], PHDR)
    pbag = records(chunks[b"pbag"], PBAG)
    pgen = gens(chunks[b"pgen"])
    pmod = records(chunks.get(b"pmod", b""), PMOD)
    inst = records(chunks[b"inst"], INST)
    ibag = records(chunks[b"ibag"], IBAG)
    igen = gens(chunks[b"igen"])
    imod = records(chunks.get(b"imod", b""), IMOD)
    shdr = records(chunks[b"shdr"], SHDR)
    smpl = chunks[b"smpl"]

    # 1. Which presets does the music name? A bank that files its drum kit
    # somewhere unusual still has to yield one, so percussion falls back.
    by_id = {}
    for index, record in enumerate(phdr[:-1]):
        preset, bank = struct.unpack("<HH", record[20:24])
        by_id[(bank, preset)] = index

    chosen = {}
    for (bank, program), keys in sorted(wanted.items()):
        index = by_id.get((bank, program))
        if index is None and bank == PERCUSSION_BANK:
            index = by_id.get((PERCUSSION_BANK, 0))
            if index is None:
                drums = [i for (b, _), i in by_id.items() if b == PERCUSSION_BANK]
                index = min(drums) if drums else None
        if index is None:
            index = by_id.get((0, program))
        if index is None and bank == PERCUSSION_BANK and lend_kit:
            index = min(by_id.values()) if by_id else None
        if index is None:
            print(f"  warning: no preset for bank {bank} program {program}; skipped")
            continue
        chosen.setdefault(index, set()).update(keys)

    if not chosen:
        raise SystemExit("none of the music's instruments exist in this bank")

    # 2. Preset zones -> instruments. A zone's generators are a list ending in
    # `instrument`; a leading zone without one is the preset's global zone and
    # is always kept.
    keep_instruments = {}
    preset_zones = {}
    layers_dropped = [0]
    for index, keys in chosen.items():
        lo, hi = zone_span(pbag, phdr[index][24:26] and index, index + 1, 0)
        lo = struct.unpack("<HH", pbag[struct.unpack("<H", phdr[index][24:26])[0]])[0]
        first = struct.unpack("<H", phdr[index][24:26])[0]
        last = struct.unpack("<H", phdr[index + 1][24:26])[0]
        zones = []
        for bag in range(first, last):
            gen_lo = struct.unpack("<HH", pbag[bag])[0]
            gen_hi = struct.unpack("<HH", pbag[bag + 1])[0]
            target = None
            for op, amount in pgen[gen_lo:gen_hi]:
                if op == GEN_INSTRUMENT:
                    target = amount
            zones.append((bag, gen_lo, gen_hi, target))
            if target is not None:
                keep_instruments.setdefault(target, set()).update(keys)

        # A preset can stack several instruments over the same keys, and SF64
        # starts every one of them as part of a single note -- so a two-layer
        # patch costs two mixer voices per note, and thirty-two channels go
        # quickly. Dropping the extra layers is the cheapest polyphony there is,
        # and it is a listening decision: audition both.
        if max_layers:
            layered = [z for z in zones if z[3] is not None]
            if len(layered) > max_layers:
                dropped = layered[max_layers:]
                zones = [z for z in zones if z not in dropped]
                layers_dropped[0] += len(dropped)
        preset_zones[index] = zones

    # 3. Instrument zones -> samples, dropping percussion zones the music never
    # reaches. This is where a fifty-sample drum kit becomes five.
    if max_layers:
        referenced = {z[3] for zones in preset_zones.values() for z in zones
                      if z[3] is not None}
        keep_instruments = {k: v for k, v in keep_instruments.items() if k in referenced}

    keep_samples = set()
    instrument_zones = {}
    for index, keys in keep_instruments.items():
        first = struct.unpack("<H", inst[index][20:22])[0]
        last = struct.unpack("<H", inst[index + 1][20:22])[0]
        zones = []
        for bag in range(first, last):
            gen_lo = struct.unpack("<HH", ibag[bag])[0]
            gen_hi = struct.unpack("<HH", ibag[bag + 1])[0]
            sample = None
            key_lo, key_hi = 0, 127
            for op, amount in igen[gen_lo:gen_hi]:
                if op == GEN_SAMPLE_ID:
                    sample = amount
                elif op == GEN_KEY_RANGE:
                    key_lo, key_hi = amount & 0xFF, (amount >> 8) & 0xFF
            if sample is None:                       # global zone: always keep
                zones.append((bag, gen_lo, gen_hi, None))
                continue
            if not keep_all_keys and not any(key_lo <= k <= key_hi for k in keys):
                continue
            zones.append((bag, gen_lo, gen_hi, sample))
            keep_samples.add(sample)
        if not any(z[3] is not None for z in zones):
            # Every zone filtered out -- the key filter was too aggressive for
            # this instrument, so keep it whole rather than emitting silence.
            zones = []
            for bag in range(first, last):
                gen_lo = struct.unpack("<HH", ibag[bag])[0]
                gen_hi = struct.unpack("<HH", ibag[bag + 1])[0]
                sample = next((a for o, a in igen[gen_lo:gen_hi] if o == GEN_SAMPLE_ID), None)
                zones.append((bag, gen_lo, gen_hi, sample))
                if sample is not None:
                    keep_samples.add(sample)
        instrument_zones[index] = zones

    # Stereo samples point at their partner; keeping one without the other
    # leaves a dangling link, so pull the partner in too.
    for index in list(keep_samples):
        link, kind = struct.unpack("<HH", shdr[index][42:46])
        if kind in (2, 4) and link < len(shdr) - 1:
            keep_samples.add(link)

    # 4. Rebuild, in dependency order: samples, then instruments, then presets.
    sample_map = {}
    new_smpl = bytearray()
    new_shdr = bytearray()
    resampled = 0
    skipped_for_pitch = 0
    for new_index, old_index in enumerate(sorted(keep_samples)):
        record = shdr[old_index]
        start, end, loop_start, loop_end, rate = struct.unpack("<IIIII", record[20:40])
        offset = len(new_smpl) // 2
        length = end - start
        data = smpl[start * 2:end * 2]

        # SF64 streams every sounding voice from ROM, so a sample's rate is a
        # per-frame DMA cost and not only a ROM one. Halving it halves the bytes
        # a held note pulls off the cartridge every audio buffer.
        loop_length = loop_end - loop_start
        pitch_critical = 0 < loop_length < LOOP_PITCH_SAMPLES
        if resample_hz and rate > resample_hz and length > 1 and not pitch_critical:
            ratio = resample_hz / rate
            data, new_length = resample(data, ratio)
            # Round rather than truncate. These loops are long enough that the
            # remaining half-sample cannot be heard as pitch, but it can be heard
            # as a click if the loop lands off the waveform period.
            loop_start = start + int(round((loop_start - start) * ratio))
            loop_end = start + int(round((loop_end - start) * ratio))
            loop_end = min(loop_end, start + new_length)
            loop_start = min(loop_start, loop_end)
            length = new_length
            rate = resample_hz
            resampled += 1
        elif pitch_critical and resample_hz and rate > resample_hz:
            skipped_for_pitch += 1

        new_smpl += data
        new_smpl += b"\0" * (SAMPLE_PADDING * 2)
        sample_map[old_index] = new_index
        new_shdr += record[:20] + struct.pack(
            "<IIIII", offset, offset + length,
            offset + (loop_start - start), offset + (loop_end - start), rate) + record[40:]

    # Re-point stereo links, or demote to mono where the partner went away.
    fixed = bytearray()
    for new_index, old_index in enumerate(sorted(keep_samples)):
        record = bytearray(new_shdr[new_index * SHDR:(new_index + 1) * SHDR])
        link, kind = struct.unpack("<HH", record[42:46])
        if kind in (2, 4):
            if link in sample_map:
                struct.pack_into("<HH", record, 42, sample_map[link], kind)
            else:
                struct.pack_into("<HH", record, 42, 0, 1)      # mono
        fixed += record
    new_shdr = fixed + b"EOS".ljust(20, b"\0") + b"\0" * (SHDR - 20)

    new_inst, new_ibag, new_igen, new_imod = bytearray(), bytearray(), bytearray(), bytearray()
    instrument_map = {}
    for new_index, old_index in enumerate(sorted(instrument_zones)):
        instrument_map[old_index] = new_index
        new_inst += inst[old_index][:20] + struct.pack("<H", len(new_ibag) // IBAG)
        for bag, gen_lo, gen_hi, sample in instrument_zones[old_index]:
            mod_lo, mod_hi = (struct.unpack("<HH", ibag[bag])[1],
                              struct.unpack("<HH", ibag[bag + 1])[1])
            new_ibag += struct.pack("<HH", len(new_igen) // IGEN, len(new_imod) // IMOD)
            for op, amount in igen[gen_lo:gen_hi]:
                if op == GEN_SAMPLE_ID:
                    amount = sample_map[amount]
                new_igen += struct.pack("<HH", op, amount)
            for record in imod[mod_lo:mod_hi]:
                new_imod += record
    new_inst += b"EOI".ljust(20, b"\0") + struct.pack("<H", len(new_ibag) // IBAG)
    new_ibag += struct.pack("<HH", len(new_igen) // IGEN, len(new_imod) // IMOD)
    new_igen += struct.pack("<HH", 0, 0)
    new_imod += b"\0" * IMOD

    new_phdr, new_pbag, new_pgen, new_pmod = bytearray(), bytearray(), bytearray(), bytearray()
    for old_index in sorted(preset_zones):
        record = phdr[old_index]
        new_phdr += record[:24] + struct.pack("<H", len(new_pbag) // PBAG) + record[26:]
        for bag, gen_lo, gen_hi, target in preset_zones[old_index]:
            if target is not None and target not in instrument_map:
                continue
            mod_lo, mod_hi = (struct.unpack("<HH", pbag[bag])[1],
                              struct.unpack("<HH", pbag[bag + 1])[1])
            new_pbag += struct.pack("<HH", len(new_pgen) // PGEN, len(new_pmod) // PMOD)
            for op, amount in pgen[gen_lo:gen_hi]:
                if op == GEN_INSTRUMENT:
                    amount = instrument_map[amount]
                new_pgen += struct.pack("<HH", op, amount)
            for record in pmod[mod_lo:mod_hi]:
                new_pmod += record
    new_phdr += (b"EOP".ljust(20, b"\0") + struct.pack("<HH", 0, 0)
                 + struct.pack("<H", len(new_pbag) // PBAG) + b"\0" * 12)
    new_pbag += struct.pack("<HH", len(new_pgen) // PGEN, len(new_pmod) // PMOD)
    new_pgen += struct.pack("<HH", 0, 0)
    new_pmod += b"\0" * PMOD

    # INFO is copied through, minus the 24-bit companion chunk we do not carry.
    info_body = b"".join(chunk(cid, body) for cid, body in info if cid != b"irom")
    sdta = chunk(b"smpl", bytes(new_smpl))
    pdta = b"".join([
        chunk(b"phdr", bytes(new_phdr)), chunk(b"pbag", bytes(new_pbag)),
        chunk(b"pmod", bytes(new_pmod)), chunk(b"pgen", bytes(new_pgen)),
        chunk(b"inst", bytes(new_inst)), chunk(b"ibag", bytes(new_ibag)),
        chunk(b"imod", bytes(new_imod)), chunk(b"igen", bytes(new_igen)),
        chunk(b"shdr", bytes(new_shdr)),
    ])
    body = (b"sfbk"
            + chunk(b"LIST", b"INFO" + info_body)
            + chunk(b"LIST", b"sdta" + sdta)
            + chunk(b"LIST", b"pdta" + pdta))

    if verbose:
        note = f", {resampled} resampled to {resample_hz} Hz" if resampled else ""
        if skipped_for_pitch:
            note += f", {skipped_for_pitch} left alone (short loop = its pitch)"
        if layers_dropped[0]:
            note += f", {layers_dropped[0]} extra layer(s) dropped"
        print(f"  presets {len(phdr) - 1} -> {len(preset_zones)}, "
              f"instruments {len(inst) - 1} -> {len(instrument_zones)}, "
              f"samples {len(shdr) - 1} -> {len(keep_samples)}{note}")
    return b"RIFF" + struct.pack("<I", len(body)) + body


def presets_in(sf2_bytes):
    """{(bank, program): index} for a SoundFont, without decoding anything else."""
    chunks, _ = read_riff(sf2_bytes)
    found = {}
    for index, record in enumerate(records(chunks[b"phdr"], PHDR)[:-1]):
        program, bank = struct.unpack("<HH", record[20:24])
        found[(bank, program)] = index
    return found


def merge(parts):
    """Concatenate several already-subsetted SoundFonts into one.

    Every table in an .sf2 indexes the next one down, so joining two banks means
    walking each table and adding the running count of everything that came
    before it -- preset bags, instrument bags, generators, samples. Sample data
    is measured in sample points rather than bytes, which is the easy thing to
    get wrong here.
    """
    out = {name: bytearray() for name in
           ("phdr", "pbag", "pmod", "pgen", "inst", "ibag", "imod", "igen", "shdr", "smpl")}
    counts = dict.fromkeys(out, 0)
    info = None

    for blob in parts:
        chunks, part_info = read_riff(blob)
        if info is None:
            info = part_info

        phdr = records(chunks[b"phdr"], PHDR)[:-1]
        pbag = records(chunks[b"pbag"], PBAG)[:-1]
        pmod = records(chunks[b"pmod"], PMOD)[:-1]
        pgen = gens(chunks[b"pgen"])[:-1]
        inst = records(chunks[b"inst"], INST)[:-1]
        ibag = records(chunks[b"ibag"], IBAG)[:-1]
        imod = records(chunks[b"imod"], IMOD)[:-1]
        igen = gens(chunks[b"igen"])[:-1]
        shdr = records(chunks[b"shdr"], SHDR)[:-1]
        smpl = chunks[b"smpl"]

        for record in phdr:
            bag = struct.unpack("<H", record[24:26])[0] + counts["pbag"]
            out["phdr"] += record[:24] + struct.pack("<H", bag) + record[26:]
        for record in pbag:
            gen, mod = struct.unpack("<HH", record)
            out["pbag"] += struct.pack("<HH", gen + counts["pgen"], mod + counts["pmod"])
        for op, amount in pgen:
            out["pgen"] += struct.pack("<HH", op,
                                       amount + counts["inst"] if op == GEN_INSTRUMENT else amount)
        for record in pmod:
            out["pmod"] += record

        for record in inst:
            bag = struct.unpack("<H", record[20:22])[0] + counts["ibag"]
            out["inst"] += record[:20] + struct.pack("<H", bag)
        for record in ibag:
            gen, mod = struct.unpack("<HH", record)
            out["ibag"] += struct.pack("<HH", gen + counts["igen"], mod + counts["imod"])
        for op, amount in igen:
            out["igen"] += struct.pack("<HH", op,
                                       amount + counts["shdr"] if op == GEN_SAMPLE_ID else amount)
        for record in imod:
            out["imod"] += record

        offset = counts["smpl"]
        for record in shdr:
            start, end, loop_start, loop_end, rate = struct.unpack("<IIIII", record[20:40])
            link, kind = struct.unpack("<HH", record[42:46])
            if kind in (2, 4):
                link += counts["shdr"]
            out["shdr"] += (record[:20]
                            + struct.pack("<IIIII", start + offset, end + offset,
                                          loop_start + offset, loop_end + offset, rate)
                            + record[40:42] + struct.pack("<HH", link, kind))
        out["smpl"] += smpl

        counts["pbag"] += len(pbag); counts["pgen"] += len(pgen); counts["pmod"] += len(pmod)
        counts["ibag"] += len(ibag); counts["igen"] += len(igen); counts["imod"] += len(imod)
        counts["inst"] += len(inst); counts["shdr"] += len(shdr)
        counts["smpl"] += len(smpl) // 2

    out["phdr"] += (b"EOP".ljust(20, b"\0") + struct.pack("<HH", 0, 0)
                    + struct.pack("<H", counts["pbag"]) + b"\0" * 12)
    out["pbag"] += struct.pack("<HH", counts["pgen"], counts["pmod"])
    out["pgen"] += struct.pack("<HH", 0, 0)
    out["pmod"] += b"\0" * PMOD
    out["inst"] += b"EOI".ljust(20, b"\0") + struct.pack("<H", counts["ibag"])
    out["ibag"] += struct.pack("<HH", counts["igen"], counts["imod"])
    out["igen"] += struct.pack("<HH", 0, 0)
    out["imod"] += b"\0" * IMOD
    out["shdr"] += b"EOS".ljust(20, b"\0") + b"\0" * (SHDR - 20)

    info_body = b"".join(chunk(cid, body) for cid, body in (info or []) if cid != b"irom")
    pdta = b"".join(chunk(name.encode(), bytes(out[name])) for name in
                    ("phdr", "pbag", "pmod", "pgen", "inst", "ibag", "imod", "igen", "shdr"))
    body = (b"sfbk"
            + chunk(b"LIST", b"INFO" + info_body)
            + chunk(b"LIST", b"sdta" + chunk(b"smpl", bytes(out["smpl"])))
            + chunk(b"LIST", b"pdta" + pdta))
    return b"RIFF" + struct.pack("<I", len(body)) + body


def parse_sources(specs):
    """[(path, bytes, presets)], {path: allowed or None}, {paths lending a kit}.

    A spec is `PATH` or `PATH:SEL[,SEL...]`, where SEL is `drums` or a General
    MIDI program number. A restricted source serves only what it was named for;
    an unrestricted one picks up whatever is left.
    """
    sources, restriction, drum_sources = [], {}, set()
    for spec in specs:
        path, _, roles = spec.partition(":")
        allowed = None
        if roles:
            allowed = set()
            for role in (r.strip() for r in roles.split(",")):
                if role in ("drums", "percussion"):
                    drum_sources.add(path)
                    allowed.add((PERCUSSION_BANK, None))
                elif role.isdigit() and 0 <= int(role) <= 127:
                    allowed.add((0, int(role)))
                else:
                    raise SystemExit(
                        f"{spec}: '{role}' is not 'drums' or a GM program number 0-127")
        restriction[path] = allowed
        sources.append((path, open(path, "rb").read()))
    available = [(path, blob, presets_in(blob)) for path, blob in sources]
    return sources, available, restriction, drum_sources


def serves(allowed, key):
    """Whether a source restricted to `allowed` may supply `key`."""
    if allowed is None:
        return True
    bank, program = key
    return ((bank, program) in allowed
            or (bank == PERCUSSION_BANK and (PERCUSSION_BANK, None) in allowed))


def assign(available, restriction, drum_sources, wanted):
    """Give each instrument to the first source allowed to serve it that has it."""
    assigned = {path: {} for path, _, _ in available}
    orphans = []
    for key, keys in sorted(wanted.items()):
        bank, _program = key
        named = [row for row in available
                 if restriction[row[0]] is not None and serves(restriction[row[0]], key)]
        general = [row for row in available if restriction[row[0]] is None]
        for path, _, have in named + general:
            drums_here = any(b == PERCUSSION_BANK for b, _ in have)
            # A ':drums' source lends its first preset as the kit wherever it
            # filed it, which is how a standalone drum bank in bank 0 is used.
            lends_kit = bank == PERCUSSION_BANK and (drums_here or path in drum_sources)
            if key in have or lends_kit:
                assigned[path][key] = keys
                break
        else:
            orphans.append(key)
    return assigned, orphans


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("songs", nargs="+", help="merged .mid files the bank must serve")
    parser.add_argument("--bank", required=True, action="append", metavar="SF2[:SEL,...]",
                        help="source .sf2, repeatable. Restrict one to particular "
                             "instruments with a suffix: 'drums' or GM program numbers, "
                             "e.g. kit.sf2:drums or brass.sf2:56,57. An unrestricted "
                             "source supplies whatever is left, in the order given")
    parser.add_argument("--out", required=True, help="trimmed .sf2 to write")
    parser.add_argument("--resample", type=int, default=0, metavar="HZ",
                        help="downsample every sample above HZ. SF64 streams from "
                             "ROM while a note sounds, so this buys frame time, "
                             "not just ROM")
    parser.add_argument("--max-layers", type=int, default=0, metavar="N",
                        help="keep at most N stacked instruments per preset. A "
                             "layered patch costs one mixer voice per layer per "
                             "note, so this is the cheapest polyphony available")
    parser.add_argument("--all-keys", action="store_true",
                        help="keep every key of each instrument, not only those played")
    args = parser.parse_args()

    wanted = scan_music(args.songs)
    if not wanted:
        raise SystemExit("no notes in any of those files")

    sources, available, restriction, drum_sources = parse_sources(args.bank)
    assigned, orphans = assign(available, restriction, drum_sources, wanted)

    print(f"music wants {len(wanted)} preset(s):")
    for (bank, program) in sorted(wanted):
        label = " (percussion)" if bank == PERCUSSION_BANK else ""
        owner = next((os.path.basename(p) for p in assigned
                      if (bank, program) in assigned[p]), "NOTHING HAS IT")
        print(f"    bank {bank:<3} program {program:<3}{label:<13} <- {owner}")
    if orphans:
        print(f"  warning: {len(orphans)} instrument(s) missing from every bank given; "
              "they will be silent")

    parts = []
    for path, blob in sources:
        if not assigned[path]:
            print(f"  {os.path.basename(path)}: contributes nothing, skipped")
            continue
        print(f"  {os.path.basename(path)}:")
        parts.append(subset(blob, assigned[path], keep_all_keys=args.all_keys,
                            lend_kit=path in drum_sources, resample_hz=args.resample,
                            max_layers=args.max_layers))

    if not parts:
        raise SystemExit("no bank given holds any instrument this music plays")

    result = parts[0] if len(parts) == 1 else merge(parts)
    os.makedirs(os.path.dirname(os.path.abspath(args.out)) or ".", exist_ok=True)
    with open(args.out, "wb") as handle:
        handle.write(result)
    total = sum(len(blob) for _, blob in sources)
    print(f"  {total:,} -> {len(result):,} bytes "
          f"({len(result) / total * 100:.1f}% of the source bank(s))")


if __name__ == "__main__":
    main()
