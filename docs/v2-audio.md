# v2: giving No Deal a sound

Design document for the audio side of v2. The game currently makes **no sound at
all** — there is no `audio_init`, no mixer, no asset, and no hit for
`audio|mixer|wav64|xm64|sound|sfx|music` anywhere under `src/`. This is the plan
for that, in the same shape as `docs/v2-presentation.md`: decisions with the
evidence attached, numbers with their source named, and guesses labelled as
guesses.

Two things are already true when you read this, and the rest of the document is
written on top of them:

- The **authoring pipeline is built and verified end to end.** `make songs`
  merges Ableton's per-part MIDI exports; `make` converts them to MID64 and
  packs them into the ROM. Two real cues are in the tree.
- The **engine decision is settled by what libdragon ships**, and it is not what
  this document was originally going to say. See section 1.

---

## 1. The music engine: MID64 + SF64, not a tracker

**Decision: author music as Standard MIDI, play it through libdragon's
SoundFont2 synthesiser. No tracker module, no MIDI→XM conversion step.**

The starting instinct was a small soundfont plus hand-written MIDI turned into a
MOD or XM. That instinct is right about everything except the last step, because
`audioconv64` in the installed toolchain converts **five** formats, not three:

```
   * WAV/MP3 => WAV64 (Waveforms)
   * XM  => XM64  (MilkyTracker, OpenMPT)
   * YM  => YM64  (Arkos Tracker II)
   * SF2 => SF64  (SoundFont 2)
   * MID => MID64 (Standard MIDI File)
```
<sub>`audioconv64 --help`, `/home/theo/.local/n64_inst/bin/audioconv64`</sub>

libdragon `preview` ships a complete MIDI stack behind those last two rows:
`mid64.h` (a Standard MIDI File player with sample-accurate dispatch),
`sf64.h` (a SoundFont2 bank, streamed from ROM), `sf64_synth.h` (a polyphonic
synth with GM1 semantics, velocity layers, pitch bend, sustain, CC7/CC10/CC11,
and voice stealing), and `midi_target.h` (the vtable that joins them). Playback
is three calls:

```c
sf64_bank_t   *bank  = sf64_load("rom:/nodeal.sf64");
sf64_synth_t  *synth = sf64_synth_create(bank);
sf64_synth_set_channels(synth, 0, MUSIC_VOICES, MIXER_PRIORITY_MUSIC);

mid64player_t *song = mid64player_load("rom:/menu_main.mid64");
mid64player_set_loop(song, true);
mid64player_play(song, sf64_synth_midi_target(synth));
```

So the thing the tracker route was a workaround *for* — "get hand-written MIDI
onto the console" — is a first-party feature. The conversion step that worried
us (there is no MIDI→XM converter on this machine, and Ableton cannot export a
module) does not need to exist.

**Verified end to end, with the real material (2026-08-19).** The menu theme
exported from Ableton, merged by `tools/mid_merge.py`, converted by
`audioconv64`:

| | menu_warmup | menu_main |
|---|---|---|
| parts | 2 | 4 |
| bars @ 150 BPM | 1 | 16 |
| duration reported by the converter | 1600 ms | 25600 ms |
| note-ons | 13 | 758 |
| **MID64 in the ROM** | **149 bytes** | **2,477 bytes** |

Twenty-six seconds of four-part music for two and a half kilobytes. That is the
whole argument in one row, and it is a measurement, not an estimate.

### Why this beats the alternatives

| | ROM per song | ROM for instruments | Authored in |
|---|---|---|---|
| **MID64 + SF64** | ~0.1 KB/bar | one shared bank, paid once | Ableton (as-is) |
| XM64 | 144–149 KiB *including* its own samples | per module, not shared | MilkyTracker/OpenMPT |
| Streamed wav64 | 5.5–44 KiB **per second** | n/a | any DAW |

The XM64 figures are two real jam modules converted with the installed tool:
`Menus.xm` (N64brew 2024) → 147,632 bytes, 48 KiB streaming RAM across 4
channels; `fishwish.xm` (moonfish, 2025) → ~149 KiB ROM, 40 KiB RAM across 8
channels. A tracker module carries its own samples, so every song pays for its
own instruments and two songs sharing a piano ship it twice. The SF64 bank is
shared by every cue in the game.

The streamed figures are measured on ~55.8 s of real rendered music, not on a
test tone: VADPCM 2,444,667 B (~44 KiB/s), ULC 303,541 B (~5.5 KiB/s), Opus
566,120 B (~10.1 KiB/s). ULC and Opus are perceptual and strongly
content-dependent — the same pipeline on a pure sine gave 1.4 KiB/s — so treat
those two as ranges. Either way, streaming costs per *second*; a sequence costs
per *bar* and a looping sequence costs nothing extra to loop.

### The honest counterweight

**No shipped N64 game in either reference corpus uses MID64 or SF64.** Across
the 2024 jam (21 minigames) and the 2025 jam (7 entries), every game with music
uses XM64 or a streamed wav64, and a repo-wide search finds zero `.mid`, `.sf2`,
`.mid64` or `.sf64` assets. The only working example anywhere on this machine is
libdragon's own `examples/audioplayer`.

That is a real gap in prior art and it should be read as a risk, not dismissed.
It is most likely explained by novelty — the SF64/MID64 headers carry 2026
dates and the jam entries predate them — but "most likely" is doing work in that
sentence. Concretely, it means we are the ones who will find the bugs.

The mitigation is that the fallback is cheap and known: XM64 is fully present,
field-proven by seventeen shipped games, and swapping to it changes the asset
pipeline and about thirty lines of C, not the cue sheet, not the channel budget,
and not the sound design below.

**What would change the decision:** if the music leans on filter sweeps or LFO
vibrato (see the trap in section 8), or if polyphony genuinely needs more than
about sixteen voices, XM64's cheaper per-note channel model becomes the better
buy.

---

## 2. The SFX engine: one small bank, played at many pitches

**Decision: one-shot `wav64` samples, resident in RAM, played through a small
round-robin channel pool, with pitch and volume varied per play.**

This is the Mario 64 approach and libdragon supports it directly:

```c
void mixer_ch_play(int ch, waveform_t *wave);
void mixer_ch_set_freq(int ch, float frequency);   // after mixer_ch_play
void mixer_ch_set_freq_ramp(int ch, float frequency, int duration, ...);
void mixer_ch_set_vol_pan(int ch, float vol, float pan);
```
<sub>`mixer.h:333,348,372,255`</sub>

It is not theoretical. Four independent shipped games do exactly this:

- **`boss_fight`** (N64brew 2024, by Tiny3D's own author) is the closest match to
  what we want. It loads each sample once with
  `parms.streaming_mode = WAV64_STREAMING_NONE` (fully resident, no streaming
  overhead), keeps four polyphonic instances of each so a sample can overlap
  itself, and randomises pitch per play:
  `mixer_ch_set_freq(ch, instance.wave->wave.frequency - var)`.
- **`phazer64`** pitches jumps at `rngf(0.5, 1.0)` of base rate and gives each
  dialogue speaker a different "typewriter" blip multiplier at `rngf(0.95, 1.05)`
  — one sample, many characters.
- **`Junkrunner64`** runs a full Doppler model, continuously recomputing
  `mixer_ch_set_freq` from relative velocity.
- **`hydraharmonics`** varies pitch per play from one shared sample.

Pitch is the cheapest variation there is: it costs no ROM, no RAM, and no
authoring. A single sharp transient played at four pitches is four sounds.

### The bank

Twelve samples, all mono, all short, covering roughly thirty cues:

| Sample | Character | Serves |
|---|---|---|
| `tick` | 20 ms dry click | cursor move (3 pitches), board toggle |
| `blip` | 60 ms bright tone | confirm, tentative pick, cancel |
| `thunk` | 80 ms low wood | back, invalid (two hits, low) |
| `latch` | 120 ms metal snap | case unlatched, button dome press |
| `hinge` | 400 ms sweep | lid falling, board slide |
| `pop` | 200 ms bright burst | prize emerging behind the flash |
| `strike` | 150 ms dull hit | a value struck off the board |
| `ring` | 1 s loop | the banker's telephone |
| `room` | 4 s loop | studio tone, crowd murmur under everything |
| `gasp` | 900 ms | crowd reaction, bad reveal |
| `cheer` | 1.4 s | crowd reaction, good reveal |
| `applause` | 3 s loop | the ending |

**Budget, from a verified constant, not an estimate.** VADPCM stores 16 samples
per frame in `2*bits + 1` bytes; at the default 4 bits that is 9 bytes per 16
samples = **0.5625 bytes per sample**, a 3.56:1 ratio against 16-bit PCM
(`mixer_internal.h:52-55`). So at 22050 Hz mono:

| Duration | ROM |
|---|---|
| 100 ms | 1.2 KB |
| 500 ms | 6.1 KB |
| 1 s | 12.1 KB |
| 4 s | 48.5 KB |

The twelve above come to roughly **160 KB**, dominated by the three long loops.
For calibration, the 2024 jam's entire shared SFX bank — sixteen sounds used by
twenty-one games — is 381,644 bytes at the same settings.

The three crowd sounds are the ones that cannot be faked with pitch, and they are
also more than half the budget. If ROM ever matters, `room` and `applause`
shorten before anything else does.

---

## 3. Channel budget

Thirty-two channels, hard (`MIXER_MAX_CHANNELS`, `mixer.h:59`), and **everything
shares them**: MIDI polyphony, SFX voices, loops. This is the one genuinely
scarce resource in the system and it wants deciding up front, not discovering.

| Channels | Owner | Why |
|---|---:|---|
| 0–15 | music synth (16 voices) | `mid64player` via `sf64_synth` |
| 16–21 | sting synth (6 voices) | short musical cues, second synth, same bank |
| 22 | `room` | ambience loop, always on |
| 23 | `ring` | the telephone, level-driven |
| 24–30 | SFX pool (7 voices) | round-robin, skipping any still playing |
| 31 | — | left free; see the stereo trap in section 8 |

libdragon's own example reserves 24 of 32 for MIDI polyphony. Sixteen is chosen
here instead because a game-show arrangement is four to six parts, not an
orchestra, and because seven free SFX voices matter more than voices seventeen
through twenty-four ever will. Both numbers are one `#define`.

**Two synths, one bank.** `sf64_synth_create` borrows the bank rather than owning
it, so a second synth on its own channel range can play stings over the music
without either sending program changes into the other's MIDI channels. This is
the one part of the design not demonstrated by any example on this machine and
is flagged accordingly in section 10.

**Priorities.** `MIXER_PRIORITY_MUSIC` is 192 and `MIXER_PRIORITY_SFX` is 64
(`mixer.h:64-66`), so if the pool is ever oversubscribed the mixer steals the
sound effect and not the music. That is the right way round.

**Volume.** `mixer_set_vol` is a single global scalar — there is no music bus and
no SFX bus. Independent sliders mean tracking two multipliers ourselves and
applying them with `mixer_ch_set_vol` per channel group. That is exactly why the
groups above are contiguous ranges.

---

## 4. The cue sheet

Every cue, what fires it, and where that code already is. Frame counts are the
constants the game already uses (`screen_playing.c:14-21`); at 60 fps, 150
frames is two and a half seconds.

### Global

| Cue | Trigger | Site |
|---|---|---|
| `SFX_CURSOR` | D-pad, grid cursor actually moved | `view_starting_box_selection.c:39-54` |
| `SFX_CURSOR` | D-pad, menu list | `screen_menu.c:110-134` |
| `SFX_CONFIRM` | A / Start accepted | `screen_menu.c:136-155` |
| `SFX_BACK` | B | `screen_high_scores.c:41-46`, `screen_settings.c:41-46` |
| `SFX_INVALID` | a rules call returned `false` | **no site yet** — see below |
| `SFX_BOARD` | prize board shown/hidden | `screen_playing.c:519-526` |

### Menu

| Cue | Trigger |
|---|---|
| `MUS_WARMUP` → `MUS_MENU` | entering the menu; warmup plays once, then the theme loops |
| `AMB_ROOM` | starts with the set and never stops |

### Choosing your case

| Cue | Trigger | Site |
|---|---|---|
| `SFX_PICK` | A sets `pendingBoxIndex` | `view_starting_box_selection.c:71-82` |
| `STING_COMMIT` + `CROWD_CHEER` | Start, `nodeal_choose_player_box` returned true | `screen_playing.c:536-546` |
| `MUS_BOARD` | starts as `View_OpeningBoxes` is entered | `screen_playing.c:73-100` |

### Opening a case

| Cue | Trigger | Site |
|---|---|---|
| `SFX_LATCH` | A, `nodeal_open_box` returned true | `view_playing.c:39-54` |
| `SFX_HINGE` | entering `View_BoxReveal` | `screen_playing.c:87-89` |
| `SFX_POP` | `revealProgress` crosses the flash threshold | `screen_playing.c:216-227` |
| `STING_REVEAL_*` | same moment, tier chosen by prize value | below |
| `SFX_STRIKE` + crowd | the value goes dark on the board | with the sting |

**The reveal sting is inverted, and this is the most important sound-design
decision in the game.** In Deal or No Deal, opening a case is *bad* when it holds
a lot of money — that money is now gone from the board. A naive "big number =
triumphant fanfare" gets the emotion exactly backwards. The ladder is
`1, 5, 10, 50, 100, 200, 500, 750, 1000, 5000, 10000, 25000, 50000, 75000,
100000, 200000, 300000, 400000, 500000, 750000, 1000000` plus the joke `1337`,
with four trash boxes (`nodeal.c:8-22`). Five tiers:

| Tier | Value | Sound | Crowd |
|---|---|---|---|
| junk | `trashName != NULL` | comic two-note fall | laugh |
| good | ≤ 1,000, and 1337 | bright rising figure | cheer |
| fine | 5,000 – 75,000 | neutral, one chord | murmur |
| bad | 100,000 – 750,000 | low brass, falling | gasp |
| disaster | 1,000,000 | the big one, held | long gasp |

The prize is readable at `view_playing.c:51`, the instant `revealedBoxIndex` is
set — one beat *before* the reveal is even entered, which is more than enough
lead time to pick the sting.

`game->round` is available too (`view_playing.c:17-26`), so `MUS_BOARD` can climb
as the rounds shorten: six cases in round one, one case by round six.

### The banker

| Cue | Trigger | Site |
|---|---|---|
| `SFX_RING` | **level**, while `dressing.phoneRinging` | `screen_playing.c:314-315` |
| `STING_BANKER` | entering the cutaway, over 150 frames | `screen_playing.c:334-351` |
| `SFX_RING` stop + `SFX_LATCH` | `bankerOfferDelay` reaches 0, or skipped | `screen_playing.c:574-582` |
| `STING_OFFER` | the number lands | `screen_playing.c:364-366` |
| `MUS_OFFER` | the decision bed, under the buttons | on entering the offer |

The phone is the one cue that is genuinely *level*-shaped rather than
edge-shaped, and the set already treats it that way: `phoneRinging` is recomputed
from scratch every frame and `studio_update` polls it. Audio should mirror that
exactly — keep the loop playing while the flag is true, stop it the first frame
it is false — rather than inventing an event.

### Deal or no deal

| Cue | Trigger | Site |
|---|---|---|
| `SFX_LATCH` (low) | either dome pressed, held 18 frames | `screen_playing.c:600-613` |
| `SFX_BLIP` | first B arms the confirmation | `screen_playing.c:609-613` |
| `STING_NODEAL` + crowd | second B, `nodeal_reject_deal` true | `screen_playing.c:584-594` |
| `SFX_THUNK` | A/Start cancels the arming | `screen_playing.c:595-598` |
| `STING_DEAL` | Start, `nodeal_accept_deal` true | `screen_playing.c:600-608` |

### The ending

| Cue | Trigger | Site |
|---|---|---|
| `MUS_FINAL` | entering `View_FinalBoxReveal`, 120 frames | `screen_playing.c:94-96` |
| `SFX_HINGE` / `SFX_POP` | reused, on the player's own case | `screen_playing.c:231-238` |
| `STING_WIN` / `STING_LOSE` | `View_GameOver`, by `game->outcome` | `screen_playing.c:470-498` |
| `SFX_APPLAUSE` | with the host's `Clap` pose | `screen_playing.c:299-311` |

**`View_FinalBoxReveal` does not always play.** Accepting the deal jumps straight
to `View_GameOver` (`screen_playing.c:606`), so nothing may assume the final
reveal happened.

### Cues with no site yet

`SFX_INVALID` has nowhere to attach. `nodeal_open_box` and
`nodeal_choose_player_box` both return `bool` and both call sites check them with
a bare `if` and no `else` — a rejected action is currently silent by
construction. Adding the sound means adding those two `else` branches. That is a
legitimate small change to make, not a reason to drop the cue.

---

## 5. How the sound layer attaches to the game

`src/logic/` must never include libdragon, so the audio layer lives entirely on
the presentation side, exactly like the renderer. But it should **not** copy
`StudioDressing` wholesale, and that is worth explaining because the reflex is to
copy it.

`StudioDressing` works by being re-derived from scratch every frame and *read*
rather than reacted to, which is what makes a skipped beat harmless. That is
perfect for level-shaped state and wrong for one-shots — and `studio.c` proves it,
because it has to hand-roll edge detection against remembered fields to get a
one-shot back out:

```c
const int opening = revealing ? dressing->revealCase : -1;
if (opening != pStudio->openingCase) { ... scene_anim_rewind(&pStudio->caseOpen); }
```
<sub>`studio.c:958-966`</sub>

Routing sound through a re-derived struct would relocate that problem, not solve
it. So: **two hooks, matched to the two shapes.**

- **One-shots are edge-triggered** by an `audio_play(SFX_LATCH)` call dropped at
  the site that already does the one-shot work — the `nodeal_*` return-value
  check, the button press, the `screen_playing_change_view` case. These are the
  sites listed in section 4.
- **Loops are level-driven** by fields on a small `AudioDressing`, filled beside
  `screen_playing_dress` and read once a frame: `phoneRinging`, `roomTone`,
  `musicCue`. The audio layer diffs them itself, in one place.

### Where the code goes

`audio_init` must precede `mixer_init` (asserted in `mixer.c:334`), and both
belong in `game_init` (`game.c:47-61`) beside the other one-time bring-up, before
`state_create()` — which is also where `studio_init` already runs, for the same
reason: the set and the sound bank both outlive every screen.

```c
audio_init(44100, AUDIO_DEFAULT_LATENCY);
mixer_init(32);
```

The per-frame poll goes in `main.c`'s loop — and **once is not enough**, which is
the single most likely way to ship this with crackling audio. See section 8.

### Settings

`ScreenSettingsState` is an empty struct today. Volume and mute are the first
real thing it would hold, copying `ScreenMenuState`'s cursor pattern. Note there
is **no persistence anywhere in the codebase** — no EEPROM, no controller pak —
so "remember my volume" is unbuilt infrastructure, not an audio-layer change.

---

## 6. Authoring

### Music

```
assets/music/
  <song>/            per-part MIDI, exported from Ableton   (committed source)
    1_bass.mid
    2_guitar.mid
    ...
    bpm.txt          the tempo, one number
  <song>.mid         merged Type-1 SMF                      (committed build input)
  nodeal.sf2         the instrument bank                    (committed source)
  banks/             candidates being auditioned            (gitignored)
```

`make songs` regenerates every `<song>.mid`; `make` converts to `.mid64`/`.sf64`.
This mirrors the model pipeline exactly — `.blend` source, `.glb` build input,
both committed, so an ordinary build needs neither Blender nor Python.

**Three things `tools/mid_merge.py` exists to fix**, each of which silently
breaks the ROM otherwise:

1. **Ableton's clip export writes no tempo.** Every file is format 0, PPQN 96,
   and carries no Set Tempo event. `mid_convert` keeps Set Tempo and drops every
   other meta event, so a merged file without one plays at the MID64 default
   rather than at 150 BPM. The tempo comes from `bpm.txt`.
2. **Every part is on MIDI channel 0.** Stacked as-is they would share one
   program and one pitch bend. Parts are assigned channels in filename order —
   which is why the menu theme's parts are numbered `1_bass`, `2_guitar`, and so
   on.
3. **Drums must land on channel 9.** That is where General MIDI keeps percussion
   and where `SF64_MODE_GM1` looks for bank 128. Anywhere else, note 36 is a bass
   note instead of a kick. Any part whose name matches `drum|perc|kit` is routed
   there automatically.

It also drops the end-of-track marker from each part, which a naive merge keeps —
a mid-track `FF 2F 00` makes strict readers stop at the first one. `audioconv64`
reports it as `ERROR: track length mismatch`; fluidsynth just renders a short
file. Both were seen while building this.

### The bank

`audioconv64` has **no preset-filtering flag** — it converts every preset in the
`.sf2`. A small bank therefore has to be small upstream, in an SF2 editor. Real
conversions, for scale:

| Source | Presets | SF2 | SF64 |
|---|---:|---:|---:|
| `Hum.sf2` (Calf) | 1 | 46,766 B | **6,882 B** |
| `florestan-full.sf2` (libdragon example) | full GM | 3,272,882 B | 999,459 B |
| `GeneralUser-v1.47.sf2` (KDE Minuet) | 269 | 31,281,184 B | 10,221,885 B |

A single-preset bank is under 7 KB. SF64 samples stream from ROM rather than
sitting in RDRAM (`sf64.h:24-25`), so a bank is a ROM cost, not a RAM one.

### Trimming: `make bank`

None of those full-bank sizes is what we actually ship, because **we do not ship
a bank — we ship the four instruments out of it that the music plays.**

`tools/sf_subset.py` reads the merged MIDI, works out which `(bank, program)`
presets are sounded and which percussion keys are struck, and writes a new `.sf2`
holding only those, with every index table rebuilt and every sample offset
remapped. Percussion is where most of the saving is: a General MIDI drum kit is
fifty-odd samples spread across the keyboard and the menu theme hits five, so
instrument zones are filtered by key range too.

| Bank | Source `.sf2` | Full `.sf64` | **Trimmed `.sf64`** |
|---|---:|---:|---:|
| `florestan-full` | 3,272,882 B | 999,459 B | **35,716 B** |
| `GeneralUser-v1.47` | 31,281,184 B | 10,221,885 B | **823,063 B** |

Twenty-eight times smaller in the first case. And it is not an approximation:
rendering the audition sequence through the trimmed bank and through the
original produces **bit-identical audio** — `cmp` on the two WAVs, for both banks
above. Trimming costs nothing but size.

The consequence is worth stating plainly, because it inverts the obvious advice:
**a bank's download size is not a reason to reject it.** A 30 MB bank and a 3 MB
bank both come out as whatever their four relevant instruments weigh. Choose on
sound. `make auditions` reports the trimmed figure for exactly this reason.

**What the trimmed size does still cost is frame time**, which section 10 found
the hard way: SF64 streams every sounding voice from ROM, so a bank made of
44 kHz multisamples is more expensive to *play* than one made of 22 kHz ones,
every frame a note is held. Choose on sound, then downsample with
`--resample`.

Trimming is an authoring step rather than part of `make`, for the same reason
`make models` is: source banks are large, not ours, and gitignored, while the
trimmed `nodeal.sf2` is small enough to commit — so an ordinary build still needs
nothing but the N64 toolchain.

Which bank supplies which instrument is recorded in
`assets/music/bank.recipe`, one source per line in priority order, because the
bank is assembled from several and that choice has to live somewhere
reproducible rather than in a shell history:

```
banks/chaosbank-v1-9.sf2:drums          # the kit
banks/rkhive-awe-rom-gm-synth.sf2:29    # the overdriven guitar
banks/jns-gm-v2.sf2                     # bass, trumpet, and anything unclaimed
```

```bash
make bank
```

`make bank` names the file it cannot find if a bank is missing, since the banks
themselves are gitignored.

### Mixing banks

`--bank` may be given more than once, and each instrument then comes from the
first bank that has it. This is what makes a partial bank worth keeping: a
standalone drum kit supplies the percussion and a General MIDI bank behind it
supplies everything else, and the output is one ordinary SoundFont.

```bash
tools/sf_subset.py --out assets/music/nodeal.sf2 \
    --bank assets/music/banks/hs-tr808-drums.sf2 \
    --bank assets/music/banks/rkhive-awe-rom-gm-synth.sf2 \
    assets/music/*.mid
# 1,501,096 -> 82,272 bytes, and 27,100 bytes of SF64
```

A source can also be restricted to particular instruments, by suffixing it with
`drums` or a comma-separated list of GM program numbers. That is what lets one
bank be used for one thing only:

```bash
tools/sf_subset.py --out assets/music/nodeal.sf2 \
    --bank assets/music/banks/chaosbank-v1-9.sf2:drums \
    --bank assets/music/banks/rkhive-awe-rom-gm-synth.sf2:56 \
    --bank assets/music/banks/jns-gm-v2.sf2 \
    assets/music/*.mid
```

reads as "drums from Chaos Bank, trumpet from AWE, everything else from JNS", and
the tool prints the routing it settled on so a typo shows up as an instrument
coming from the wrong place rather than as a mystery in the mix. Restricting a
source to `drums` also lets it lend its kit from wherever it filed it, which
several standalone drum banks need because they use an ordinary melodic preset
rather than bank 128.

**A kit only mixes cleanly if its key mapping is General MIDI.** Our drum part
plays notes 36, 38, 42, 47 and 49 — kick, snare, closed hat, tom, crash. A bank
that maps its samples elsewhere will either play the wrong drum or, if no zone
covers those keys at all, none. `sf_subset.py` notices the second case and keeps
that instrument whole rather than emitting silence, which shows up as a
suspiciously large trimmed size — the 909 kit went from 2 presets to 1 and still
kept all 42 of its samples, which is the tool saying "I could not tell what you
wanted here."

### The candidates

Thirteen CC0/permissive banks were gathered into `assets/music/banks/`, each with
a `.LICENCE.txt` recording the licence and the URL that states it. Seven play the
whole song; five are partial and useful as ingredients. Trimmed ROM cost:

| Bank | source | trimmed `.sf64` | covers |
|---|---:|---:|:--:|
| `rkhive-awe-rom-gm-synth` | 1,068 KiB | **34 KiB** | 4/4 |
| `chaosbank-v1-9` | 11,757 KiB | 143 KiB | 4/4 |
| `rkhive-heavy-drums-gm` | 549 KiB | 212 KiB | 4/4 |
| `masterpiece-gm` | 28,524 KiB | 438 KiB | 4/4 |
| `jns-gm-v2` | 32,410 KiB | 495 KiB | 4/4 |
| `generaluser-gs` | 31,562 KiB | 858 KiB | 4/4 |
| `unison-gm` | 28,572 KiB | 1,168 KiB | 4/4 |
| `hs-tr808-drums` | 398 KiB | 15 KiB | percussion only |
| `MIX-808-awe` (hybrid) | — | 27 KiB | 4/4 |

Hybrids of those, auditioned against the menu theme:

| Combo | kit | guitar | bass / trumpet | `.sf64` |
|---|---|---|---|---:|
| A | chaosbank | jns-gm-v2 | jns / **awe** | 340,122 B |
| B | chaosbank | jns-gm-v2 | jns / jns | 541,689 B |
| **C — chosen** | chaosbank | **awe** | jns / jns | **378,799 B** |

Note that the largest source bank and the smallest are two hundred kilobytes
apart after trimming and thirty megabytes apart before it. The ordering above is
not the ordering of the downloads.

No SF2 editor is installed on this machine; Polyphone is the standard free one.
It is no longer needed for size, only for hand-editing an instrument.

### Auditioning banks

Picking the bank is simultaneously an artistic choice, a ROM budget, and a
compatibility check, and it is easy to make it on only the first of the three.
`make auditions` makes all three visible at once: it renders the game's own
music through every candidate `.sf2`, and prints what each would cost as an
`.sf64` alongside how many of its instruments lean on the features SF64
discards.

```bash
# drop candidates in assets/music/banks/ (gitignored), then:
make auditions
```

```
bank                                      sf2  ROM, trimmed   dropped by SF64
------------------------------------------------------------------------------
florestan-full                       3,196 KiB       35 KiB   modulation LFO x4, modulation envelope x3
GeneralUser-v1.47                   30,548 KiB      804 KiB   filter x3, modEnvToFilterFc x3, ...
```

The middle column is the size **after trimming**, and the last column counts only
the instruments we actually use — both are the numbers that decide anything.

The audition sequence is warmup + theme + theme by default, so one listen covers
the segue *and* the loop point. `tools/sf_audition.py` takes `--song FILE:N` for
anything else.

That third column is the reason this is a tool and not a one-off command. A bank
that sounds right in `fluidsynth` and reports two hundred instruments relying on
filters will not sound the same on the console, and the only way to find that out
otherwise is to build a ROM and listen to it.

### SFX

`assets/sfx/*.wav` → `filesystem/*.wav64`, converted `--wav-mono --wav-resample
22050 --wav-compress 1`. That matches near-universal jam practice: VADPCM by
default, mono, 22050 Hz even where the AI itself runs at 44.1 or 48 kHz.

---

## 7. ROM and RAM budget

The ROM is 344,064 bytes today and a cartridge holds 8–32 MB, so audio is not
remotely ROM-bound. It is worth writing down anyway because the numbers say which
decisions matter.

| Item | ROM |
|---|---:|
| every music cue (~10 sequences) | ~25 KB |
| SF64 instrument bank, trimmed | ~35–120 KB |
| twelve SFX | ~160 KB |
| **total** | **~220–305 KB** |

Audio roughly doubles the ROM and remains under 3% of an 8 MB cartridge. For
comparison the 2024 jam asked each of its twenty-one minigames to stay under
2 MiB of compressed assets, alone.

RAM is the tighter one and is not yet measured. `mixer_init` allocates one sample
buffer per channel, sized by that channel's bit depth and frequency limits, so
thirty-two channels cost more than sixteen do — the header is explicit that
raising `num_channels` costs memory but not CPU. Raising a channel's frequency
ceiling with `mixer_ch_set_limits` costs more again; libdragon's example raises
its MIDI voices to 96 kHz. Resident SFX are the other half: the twelve above,
fully preloaded, are the ~160 KB from the table. Both are measurable with
`sys_get_heap_stats` the moment there is code, and section 10 keeps that open.

---

## 8. What will bite you

The rendering equivalent of this list cost several afternoons. This one is
assembled from libdragon's source, twenty-eight shipped games, and the two bugs
already hit while building the pipeline.

- **One `mixer_try_play()` per frame is not enough.** The header says to call it
  "many times during one frame… not polling often enough will result in audio
  stutter", and the jam corpus shows exactly that happening: the 2024 harness
  calls it once, and individual minigames that render heavily with Tiny3D added
  their own extra calls — `spacewaves` calls it **four times a frame**,
  deliberately bracketing the `t3d_frame_start`/draw block. We render a
  twenty-model set every frame. Plan for calls around the 3D pass, not one at the
  top of the loop, and measure with the per-camera `perf:` line that already
  exists.
- **The mixer is an RSP overlay, exactly like Tiny3D's microcode.** `mixer_init`
  registers it with `rspq_overlay_register`, so every poll between t3d commands
  can force an IMEM/DMEM overlay swap. rspq instruments this with a named
  profiling slot (`RSPQ_PROFILE_CSLOT_OVL_SWITCH`), which means it is a real cost
  someone thought worth measuring. No microsecond figure exists anywhere; it has
  to be measured here.
- **A stereo `wav64` silently eats two channels.** It plays on `ch` and `ch+1`,
  and it is *forbidden* to call mixer functions on `ch+1` until it stops. A 2024
  entrant left the scar tissue in a comment: `wav64_play(&sfx_stop, 30);//!!!!!!!!!!!!!!!!!!cannot call on secondary stereo channel 31`.
  Keep SFX mono and leave channel 31 free.
- **`mixer_ch_set_freq` must be called *after* `mixer_ch_play`.** Set before, it
  is overwritten by the waveform's own rate.
- **`audio_init`'s second argument is a latency float, not a buffer count.** The
  `4` that five jam entries pass looks like "four buffers" and is not:
  `AUDIO_DEFAULT_LATENCY` is `AUDIO_INIT_LATENCY_MS(160)` = `160*25/1000` = 4.0
  exactly. Write the constant.
- **`audio_init` before `mixer_init`**, asserted.
- **Compression levels 2 and 3 need `wav64_init_compression(level)`** before any
  file using them is opened. Level 1 (VADPCM, the default) does not. Opus is not
  supported for XM64 at all.
- **SF64 silently drops four SoundFont features**: filter, `modEnvToFilterFc`,
  modulation envelope, modulation LFO, and vibrato LFO. This is not a corner
  case — converting GeneralUser reported them missing on 191, 177, 113, 237 and
  235 instruments respectively. A patch built on a filter sweep will convert
  cleanly and play flat. Audition through the converted SF64, never through the
  source SF2 in a desktop synth.
- **A mid-track end-of-track marker truncates the file.** Merging MIDI by
  concatenating parsed tracks keeps each part's `FF 2F 00`, and readers stop at
  the first. `mid_merge.py` drops them; anything else that touches MIDI must too.
- **`mid64player_set_loop` loops the whole sequence only** — "loop points inside
  the file are not supported". A warmup that must not repeat is therefore a
  *separate file* from the loop it leads into. See section 9.
- **Every timed beat is skippable**, per `AGENTS.md`. Any loop tied to a beat
  must be stopped at the skip branch, not only at the timeout.
- **The cursor can "move" without moving.** `grid_move_cursor_masked` returns the
  index unchanged when the cursor is already on the only selectable cell, so a
  cursor sound hung off the call fires on a dead input near the end of a game.
  Compare the index before and after.
- **`make bank` is not run by `make`.** The committed `nodeal.sf2` is trimmed to
  the instruments the songs used *at the time it was built*. Add a part on a new
  program, and that part is silently absent — the sequence still plays, the
  synth just finds no preset. Re-run `make bank` whenever a song gains an
  instrument. `tools/sf_subset.py` warns about a preset it cannot find, so run it
  and read the output rather than assuming.
- **The emulator harness has no audio at all.** `tools/emu/n64emu.py` sets
  ares' `Audio/Driver` to `None` on purpose — "Never open an audio device: this
  runs beside somebody's work". Nothing in the headless path can currently hear
  the ROM, so `make emu` will not catch a silent regression.

---

## 9. The warmup, and how a cue leads into a loop

`menu_warmup` is one bar and `menu_main` is sixteen. The warmup should play once
on reaching the menu — at boot, and again on returning from a game — and hand
over to the theme, which loops.

MID64 loops whole sequences only, so this is two files and one switch. The
switch lands on a bar line, which is the most forgiving place for it, and the
timing needs no new machinery because the game already thinks in frames: one bar
at 150 BPM is 1.6 s, which is **96 frames**.

```
enter menu -> play menu_warmup (loop off), count 96 frames
           -> play menu_main   (loop on)
```

There is no "is it playing" query on `mid64player_t`; there is
`mid64player_tell_ms` and `mid64player_get_duration_ms`. A frame counter is both
simpler and consistent with `bankerOfferDelay` and friends.

**If the seam is audible**, the fallback is to build a seventeen-bar
`menu_intro.mid64` — warmup *plus* one pass of the theme, loop off — and switch
to the looping sixteen-bar file when it ends. That moves the switch to a point
where the same material is already sounding, at a cost of about 2.5 KB. The
stitched preview rendered while writing this (`warmup → theme → theme`) is what
that seam sounds like if it is gapless.

The same pattern covers `MUS_BOARD` escalating by round: separate sequences,
switched at a bar line, rather than one sequence with internal loop points.

---

## 10. What bringing the sound up actually showed (2026-08-19)

Milestone A1 was deliberately the first and deliberately small, on the argument
that the riskiest unknown was not a format choice but whether the mixer and
Tiny3D fit in one frame together. That was the right guess, and the answer was
no — until the set gave something back. Everything below is measured under
`ares`, which runs an RSP interpreter and is not a timing reference for
hardware; the comparisons between rows are worth more than the rows.

**Two MID64 players must not share one synth.** The menu warmup handing over to
the theme asserted inside libdragon: `sf64 midi_target: clock went backwards`.
The synth carries an absolute sample clock. `mid64player_stop` only *requests* a
stop — the work happens later on a mixer event and resets that clock to the
stopping player's position — while `mid64player_play` resets it to zero,
synchronously. Hand over between two players on one synth and those land in
either order, and when the stop lands second the next `process()` sees time
running backwards. It cannot be ordered around from outside, so the warmup and
the theme get a synth each. That also settles the open question about two
`sf64_synth_t` sharing one `sf64_bank_t`: they do, the bank is borrowed, and it
costs nothing.

**The mixer costs nothing until something plays.** With `audio_init`,
`mixer_init` and the bank all up but no sequence running, the menu held
16,714 µs — the same to within three microseconds as before any audio existed.
Every microsecond below is the cost of *playing*, not of having a mixer.

**Polling more often is free.** Three `mixer_try_play()` calls a frame and one
measured the same, 18,093 against 18,148. The overlay switch that rspq
instruments is real but is not what this costs, so bracketing the 3D pass with
extra polls buys underrun protection for nothing. Keep doing it.

**The cost is per voice, and it is streaming.** Frame time against reserved
polyphony, on the same music:

| Voices | µs/frame | over silent |
|---:|---:|---:|
| 8 | 17,422 | +708 |
| 12 | 17,673 | +959 |
| 16 | 18,093 | +1,379 |

About 85 µs per voice. And halving the *output* sample rate barely moved it —
44,100 Hz cost 18,093, 32,000 cost 18,008, 22,050 cost 17,842 — which rules out
the mixing itself and points at the per-note work. `sf64_load` calls
`wav64_loadfd(fd, name, NULL)`, and a NULL parameter block means
`WAV64_STREAMING_FULL`: **SF64 streams every sounding voice off the cartridge,
always, with no way to preload it.**

**So a bank's sample rate is a per-frame cost, not a ROM one.** This corrects
section 6, which said size was only ROM and to choose purely on sound. Choose on
sound — but then downsample, because the bytes a held note pulls off the ROM
every audio buffer are proportional to its sample rate:

| Bank | `.sf64` | µs/frame | over silent |
|---|---:|---:|---:|
| the 27 KB hybrid | 27,100 B | 17,462 | +748 |
| Combo C as chosen | 378,799 B | 18,093 | +1,379 |
| **Combo C at 22 kHz** | **212,720 B** | **17,679** | **+965** |

`sf_subset.py --resample` does it, and `RESAMPLE 22050` in `bank.recipe` records
it. Thirty percent of the frame cost and forty-four percent of the ROM, for a
halved sample rate on material that is going out of a 1996 console into a
television.

**The set had no headroom, and that was the actual problem.** Section 3 recorded
every camera at about 16.7 ms and said plainly that this meant "kept up", not
"how much room". It meant almost none. The menu drew the entire asset
inventory — which was a test of the asset pipeline rather than a composition,
and section 8 of `docs/v2-presentation.md` says so — and it was also the shot
with the least room for music to fit into. Dropping one of the two show models
and the large cash stack from the menu, and nothing else, put it back:

| | µs/frame |
|---|---:|
| menu, music, before the trim | 18,093 |
| menu, music, after | **16,690–16,736** |

Sixty frames a second with the theme playing. The lesson is not about audio: a
shot with no measurable headroom is a shot that cannot accept a new feature, and
the game had five of those and did not know it.

**Superseded the same day, by hardware.** That "sixty" is an `ares` number and
`ares` is about 1.6× optimistic. A PAL console runs the menu at 24 320–26 854 µs
and the silent board shot at 27 115–28 804 — about 37 fps, and about 36 with no
audio at all. See section 3 of `docs/v2-presentation.md` for the full table.

Two things survive that correction and one does not. The relative costs above
are still right, and so is the finding that the menu was drawing more than it
needed. What does not survive is the conclusion: the menu did not go back to
sixty, because it had never been at sixty. **Audio is a passenger.** The board
shot is the most expensive in the game, it is silent, and it was over budget
before this document existed. Optimising the sound layer would not have moved
it, and tuning voice counts against emulator frame times — which the rest of
this section does at length — was measuring the wrong thing with the wrong
instrument.

The measurements below are kept rather than deleted, because the *shapes* they
found are real and were confirmed on hardware: cost scales with reserved voices,
the mixer is free until something plays, polling is free, and bank sample rate
is a per-frame cost. Only the absolute numbers, and the verdicts drawn from
comparing them to a vsync period, are wrong.

**RDRAM: 51,232 bytes**, for the bank, two synths, two sequences, and sixteen
voices with their ceiling raised to 96 kHz. That answers the RAM question that
had been open since this document was written.

**Not open any more, and not ours: the gameplay cameras.** The wide grid runs
27 115–28 804 µs on hardware *with no audio at all*, against a 16 715–20 031 µs
frame. When `MUS_BOARD` lands in A4 it will arrive at a shot that is already
40% over budget for reasons that have nothing to do with sound. That is a
rendering problem and it gets its own session; the audio milestones continue
against the emulator, which is a fine instrument for "does it play the right
notes at the right time" and a useless one for "does it fit".

## 11. Open questions

1. **Does the seam land cleanly on hardware?** Switching `mid64player`s costs a
   load and a `mixer_ch_stop` sweep; whether that is audible between bar sixteen
   and bar one is unknown until it runs.
2. ~~**Two `sf64_synth_t` sharing one `sf64_bank_t`.**~~ **Answered: they do**,
   and the design now requires it — see section 10, where sharing one synth
   between two sequences turned out to be the thing that does not work.
3. ~~**What does the mixer cost against Tiny3D?**~~ **Measured: about 85 µs per
   reserved voice, and it is sample streaming rather than mixing.** See section
   10. What remains open is the same question on real hardware.
4. ~~**How much RDRAM?**~~ **51,232 bytes** for the bank, two synths, two
   sequences and sixteen voices. SFX are not in that figure yet.
5. **Which bank?** Open, and now purely an artistic question — thirteen
   candidates are in the tree and rendered, and the decision is a listening one.
   The likely shape is a hybrid: a kit from one bank under melodics from
   another.
6. **Nobody has shipped MID64 on this hardware.** Section 1 argues why that is
   acceptable and what the fallback is, but the first bug found will be ours.
7. ~~**Headless verification.**~~ **Partly answered.** `make emu EMU_FLAGS=--audio`
   opens a real device pointed at a null sink, so the AI drains at the right
   rate; and every cue logs `sound: missing <path>` if its asset is absent, so a
   mis-wired cue is visible without hearing anything. What is still missing is
   any check that the *right* sound played. Verifying "does the ROM make the right noise" without a person
   listening needs either an ares audio sink or a ROM-side assertion — for
   example logging every cue it fires, which `debugf` already carries to `rom.log`
   and which would catch a mis-wired cue without hearing anything.
8. **Persistence.** No EEPROM or controller pak support exists, so volume and
   mute cannot survive a power cycle yet — nor does the PAL60 setting that now
   shares that screen.
9. **PAL.** A PAL console runs the game at 50 Hz, which gives every frame 20,000
   µs instead of 16,683 — so the audio's ~1 ms fits considerably more
   comfortably there than the measurements in section 10 suggest. It also runs
   every beat in the game a fifth slow, since they are counted in frames; the
   music is the one part already converted through the real refresh rate. See
   the PAL section of `AGENTS.md`.
9. **Does Ableton's arrangement export differ from its clip export?** Everything
   here is derived from six clip exports. If the arrangement export carries a
   tempo map or multiple channels, `mid_merge.py` should notice rather than
   quietly overriding it.

---

## 12. What building the whole soundtrack showed (2026-08-20)

**The music is generated, and that is a real answer rather than a placeholder
excuse.** `tools/compose_cues.py` writes fifteen cues as per-part MIDI in the
same shape Ableton exports, so they merge through the same `make songs` path as
the hand-written theme and any one of them can be replaced by opening its folder
and re-exporting. All of it is G Mixolydian on the four presets the bank
carries; tempo moves where the beat does (96 for the banker's call, 112 for the
ending that loses, 120 for the million).

**A "voice" being a region is what set the whole channel budget.** The
overdriven guitar shipped as two stacked layers, so a thirteen-note arrangement
needed twenty-two voices, twenty-four channels of reservation, and left two for
sound effects. `sf_subset.py --max-layers 1` drops the second layer for 488
bytes — the layers share nearly all their samples — and was judged
indistinguishable in an A/B. That single decision is where the seven-voice
effects pool came from.

**Sound effects stream, and the reason is a landmine rather than a measurement.**
Preloading (`WAV64_STREAMING_NONE`) is the right choice for frame time and was
what this did first. It asserts: libdragon's preload path invalidates a cache
line range and requires address *and length* to be sixteen-byte aligned
(`wav64.c:246`), while the length follows from the sample count. Our own samples
could be padded to suit; a WAV somebody drops into `assets/sfx/` could not, and
it would fail as a boot-time assertion in `n64sys.c` with nothing pointing at
their file. Streaming costs microseconds. That costs an afternoon.

**Two judgements ended up in the sound layer rather than the rules**, and both
belong there. The reveal tiers are inverted — a revealed case is *removed* from
the board, so the million is the bad one — and the ending is chosen by what the
player walks away with rather than by the outcome flag, because taking the deal
is not losing and keeping a case that held a rubber duck is not winning. The
rules never compute what the player could have had, so the ten-thousand
threshold is a judgement about an amount and is written down as one.

**Two cues existed only as silence before this.** A rejected action had no sound
because neither call site had an `else` to hang one on, and silence there reads
as a dropped input rather than a refusal. And the grid cursor now clicks only
when it actually moved, because `grid_move_cursor_masked` returns its argument
unchanged when the cursor is already on the last selectable cell — a sound hung
off the button press fires on a dead input every time, near the end of every
game.

## 13. Milestones

Each is independently audible, and none blocks the others' assets.

| | Milestone | State |
|---|---|---|
| A0 | Pipeline: Ableton → merged MIDI → MID64 → ROM, Makefile rules, `make songs` | **done** |
| A1 | `audio_init`/`mixer_init`, the per-frame poll, frame cost re-measured per camera | **done** — and it found the headroom problem in section 10 |
| A2 | The bank: audition candidates, pick one, `make bank`, and play `menu_warmup` → `menu_main` on the menu | **done** — thirteen auditioned, Combo C chosen, 60 fps on the menu |
| A3 | The SFX layer: the twelve samples, the pool, pitch variation | **done** — `tools/gen_sfx.py`, 137 KB, streamed (see below) |
| A4 | The cue sheet wired, including the inverted reveal tiers | **done** |
| A5 | Stings, crowd, room tone | **done** — fifteen cues from `tools/compose_cues.py` |
| A6 | Settings: volume and mute | **done** — two buses, no persistence |
| A7 | Hardware pass | **partly done** — A1/A2 verified on a PAL console; it found three defects the emulator could not |

A1 is deliberately first and deliberately small. The riskiest unknown in this
whole document is not a format choice — both formats are real and both convert —
it is whether the mixer and Tiny3D fit in one frame together. That is answerable
with one sound and the frame timer that already exists, before any content is
authored against the answer.
