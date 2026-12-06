#include <libdragon.h>
#include "sound.h"
#include "../expansion.h"

// The instrument bank every musical cue plays through. It is assembled from
// three SoundFonts by `make bank` and trimmed to the instruments the sequences
// actually use, so it is a few hundred kilobytes rather than ten megabytes.
// Samples stream from ROM, so this is a ROM cost and not an RDRAM one.
#define SOUND_BANK_PATH "rom:/nodeal.sf64"

// A sequence is only notes; the sound comes from the bank. The menu is two
// files rather than one because MID64 loops whole sequences and has no internal
// loop point, so a warmup that must not repeat cannot live in the same file as
// the theme that must.
#define MUSIC_MENU_WARMUP "rom:/menu_warmup.mid64"

// The long cues, indexed by SoundMusic. A cue that loops plays until something
// else replaces it; one that does not is covering a beat the game is already
// counting in frames, and stopping itself at the end is the point.
static const struct
{
    const char *path;
    bool loop;
} musicCues[SoundMusic_Count] = {
    [SoundMusic_None] = {NULL, false},
    [SoundMusic_Menu] = {"rom:/menu_main.mid64", true},
    [SoundMusic_Board] = {"rom:/board.mid64", true},
    [SoundMusic_Banker] = {"rom:/banker.mid64", false},
    [SoundMusic_Offer] = {"rom:/offer.mid64", true},
    [SoundMusic_Final] = {"rom:/final.mid64", false},
};

static const char *const stingCues[SoundSting_Count] = {
    [SoundSting_None] = NULL,
    [SoundSting_Commit] = "rom:/commit.mid64",
    [SoundSting_RevealJunk] = "rom:/reveal_junk.mid64",
    [SoundSting_RevealGood] = "rom:/reveal_good.mid64",
    [SoundSting_RevealFine] = "rom:/reveal_fine.mid64",
    [SoundSting_RevealBad] = "rom:/reveal_bad.mid64",
    [SoundSting_RevealDisaster] = "rom:/reveal_disaster.mid64",
    [SoundSting_OfferLands] = "rom:/offer_lands.mid64",
    [SoundSting_Deal] = "rom:/deal.mid64",
    [SoundSting_NoDeal] = "rom:/nodeal.mid64",
    [SoundSting_Win] = "rom:/win.mid64",
    [SoundSting_Lose] = "rom:/lose.mid64",
};

// The mixer resamples a note by playing its sample faster, so a voice's ceiling
// has to allow for the highest note the bank will be asked for. libdragon's own
// audioplayer uses this figure; it costs sample-buffer RAM per voice.
#define MUSIC_VOICE_MAX_HZ 96000

// The one-shot bank.
//
// These stream from ROM by default and are held in RDRAM when an Expansion Pak
// is present, which is the one place in this game where four extra megabytes
// buy anything (see src/expansion.h). It matters most for the two loops:
// SoundLoop_Room sounds from boot until the console is switched off, so
// streamed it is a voice reading off the cartridge for the entire run of the
// game. All twelve waveforms together are about 130 KB.
//
// Preloading used to be unsafe and the comment here used to say so at length:
// libdragon's preload path invalidates a cache-line range and requires the
// address and the length to be sixteen-byte aligned, and the length followed
// from the sample count, so an arbitrary recording could fail as a boot-time
// assertion in an unrelated file. That is fixed upstream -- every size in
// wav64.c's allocation is now ROUND_UP(..., 16), including the preloaded
// samples -- so the hazard is gone and the note is kept only so that nobody
// re-derives the old conclusion from the old libdragon.
//
// VADPCM preloads stay compressed in RDRAM rather than being expanded, so this
// costs about what the files cost on the cartridge.
static wav64_loadparms_t *sound_load_parms(void)
{
    static wav64_loadparms_t preload = {.streaming_mode = WAV64_STREAMING_NONE};
    return expansion_present() ? &preload : NULL;
}

static const char *const effects[SoundFx_Count] = {
    [SoundFx_None] = NULL,
    [SoundFx_Tick] = "rom:/tick.wav64",
    [SoundFx_Blip] = "rom:/blip.wav64",
    [SoundFx_Thunk] = "rom:/thunk.wav64",
    [SoundFx_Latch] = "rom:/latch.wav64",
    [SoundFx_Hinge] = "rom:/hinge.wav64",
    [SoundFx_Pop] = "rom:/pop.wav64",
    [SoundFx_Strike] = "rom:/strike.wav64",
    [SoundFx_Gasp] = "rom:/gasp.wav64",
    [SoundFx_Cheer] = "rom:/cheer.wav64",
};

static const struct
{
    const char *path;
    int channel;
} loops[SoundLoop_Count] = {
    [SoundLoop_Room] = {"rom:/room.wav64", SOUND_CH_ROOM},
    [SoundLoop_Ring] = {"rom:/ring.wav64", SOUND_CH_RING},
};

typedef struct
{
    sf64_bank_t *bank;

    // Two synthesisers, one bank. The bank is borrowed rather than owned, so
    // sharing it costs nothing -- but each synth keeps its own absolute sample
    // clock, and that is the reason there are two of these rather than one.
    //
    // mid64player_stop only *requests* a stop: the work happens later, on a
    // mixer event, and it resets the target's clock to the stopping player's
    // position. mid64player_play resets the same clock to zero, synchronously.
    // Hand over between two players on one synth and those two land in either
    // order; when the stop lands second the synth's clock jumps forward under
    // the new sequence, the next process() sees time running backwards, and
    // libdragon asserts. That is not a race we can order our way out of from
    // outside, so the two sequences get a synth each.
    sf64_synth_t *musicSynth;  // whatever long cue is running
    sf64_synth_t *shortCues;  // one-shot musical cues: the warmup, and stings

    // One player per synth, and that is an invariant rather than a convenience.
    // Two sequences on one synth is the race that asserts `clock went
    // backwards`, so `cue` is the ONLY player ever attached to `shortCues` --
    // the menu warmup and every sting share it, and whichever wants it next
    // closes it first. Keeping them in separate fields is what let a sting
    // survive into the menu warmup and crash the game after a deal.
    mid64player_t *music;   // on musicSynth
    mid64player_t *cuePlayer;  // on shortCues: the warmup, or a sting

    wav64_t *effect[SoundFx_Count];
    wav64_t *loop[SoundLoop_Count];
    bool looping[SoundLoop_Count];
    int nextEffectChannel;
    float musicVolume;
    float effectsVolume;

    SoundMusic cue;
    SoundMusic afterWarmup;
    // Frames left of the warmup before the theme takes over. The handoff is a
    // frame count rather than a query because mid64player has no "still
    // playing" call, and because the rest of this game already measures beats
    // in frames.
    int handoff;

    bool ready;
} Sound;

static Sound sound;

// libdragon reports the display's real refresh rate, which is 60 on NTSC and 50
// on PAL -- and this ROM is region-free, so the warmup would hand over a fifth
// of a second late on a PAL console if this were hardcoded.
static int frames_for_ms(uint32_t milliseconds)
{
    float rate = display_get_refresh_rate();
    if (rate <= 0.0f) rate = 60.0f;
    return (int)((milliseconds * rate) / 1000.0f + 0.5f);
}

// Closing rather than stopping, everywhere, and the distinction is load-bearing:
// mid64player_close removes the player's mixer event and resets the target's
// clock inline, while mid64player_stop only asks for that to happen later. Two
// sequences handing over on one synth is exactly the race that asserts, so the
// outgoing one is always fully gone before the incoming one starts.
static void sound_close_player(mid64player_t **player)
{
    if (*player)
    {
        mid64player_close(*player);
        *player = NULL;
    }
}

// Everything that wants the shortCues synth goes through here, so there is
// exactly one place that can get the ordering wrong.
static mid64player_t *sound_play_cue(const char *path, bool loop)
{
    sound_close_player(&sound.cuePlayer);
    if (!path) return NULL;

    sound.cuePlayer = mid64player_load(path);
    if (!sound.cuePlayer)
    {
        debugf("sound: missing %s\n", path);
        return NULL;
    }
    mid64player_set_loop(sound.cuePlayer, loop);
    mid64player_play(sound.cuePlayer, sf64_synth_midi_target(sound.shortCues));
    return sound.cuePlayer;
}

static void sound_stop_music(void)
{
    // Deliberately does not touch the cue player. A sting fired on the way into
    // a view -- the commit sting, say, immediately before the board bed starts
    // -- would otherwise be cut off by the music change it triggered. The cue
    // slot is freed by whatever needs the synth next, not by this.
    sound_close_player(&sound.music);
    sound.handoff = 0;
    sound.afterWarmup = SoundMusic_None;
}

static void sound_play_music(SoundMusic cue)
{
    sound_close_player(&sound.music);
    if (cue <= SoundMusic_None || cue >= SoundMusic_Count) return;
    if (!musicCues[cue].path) return;

    sound.music = mid64player_load(musicCues[cue].path);
    if (!sound.music)
    {
        debugf("sound: missing %s\n", musicCues[cue].path);
        return;
    }
    mid64player_set_loop(sound.music, musicCues[cue].loop);
    mid64player_play(sound.music, sf64_synth_midi_target(sound.musicSynth));
}

void sound_init(void)
{
    heap_stats_t before;
    sys_get_heap_stats(&before);

    // Order matters: mixer_init asserts that the audio subsystem is already up.
    audio_init(44100, AUDIO_DEFAULT_LATENCY);
    mixer_init(SOUND_CHANNELS);

    sound.bank = sf64_load(SOUND_BANK_PATH);
    if (!sound.bank)
    {
        // A missing bank costs the sound and not the run, the same way a
        // missing model costs the model. Say so, because silence is otherwise
        // indistinguishable from a cue that was never wired up.
        debugf("sound: no bank at %s; the game will be silent\n", SOUND_BANK_PATH);
        return;
    }

    // The sequences are written against General MIDI: channel 10 is the drum
    // kit, and the merged files put percussion there. Without GM1 the kit plays
    // as whatever melodic instrument channel 10 happens to hold.
    sound.musicSynth = sf64_synth_create(sound.bank);
    sf64_synth_set_mode(sound.musicSynth, SF64_MODE_GM1);
    sf64_synth_set_channels(sound.musicSynth, SOUND_MUSIC_FIRST, SOUND_MUSIC_VOICES,
                            MIXER_PRIORITY_MUSIC);

    sound.shortCues = sf64_synth_create(sound.bank);
    sf64_synth_set_mode(sound.shortCues, SF64_MODE_GM1);
    sf64_synth_set_channels(sound.shortCues, SOUND_STING_FIRST, SOUND_STING_VOICES,
                            MIXER_PRIORITY_MUSIC);

    for (int channel = SOUND_MUSIC_FIRST;
         channel < SOUND_STING_FIRST + SOUND_STING_VOICES; ++channel)
    {
        mixer_ch_set_limits(channel, 0, MUSIC_VOICE_MAX_HZ, 0);
    }

    for (int fx = SoundFx_None + 1; fx < SoundFx_Count; ++fx)
    {
        if (!effects[fx]) continue;
        sound.effect[fx] = wav64_load(effects[fx], sound_load_parms());
        if (!sound.effect[fx]) debugf("sound: missing %s\n", effects[fx]);
    }

    for (int id = 0; id < SoundLoop_Count; ++id)
    {
        sound.loop[id] = wav64_load(loops[id].path, sound_load_parms());
        if (!sound.loop[id]) debugf("sound: missing %s\n", loops[id].path);
        else wav64_set_loop(sound.loop[id], true);
    }

    sound.nextEffectChannel = SOUND_SFX_FIRST;
    sound.musicVolume = 1.0f;
    sound.effectsVolume = 1.0f;
    sound.ready = true;

    heap_stats_t after;
    sys_get_heap_stats(&after);
    // The requested rate and the achieved one are not the same number. The AI
    // divides the video clock, so it can only land on certain frequencies, and
    // an emulator paced by its own audio device cares about the difference.
    debugf("sound: ready, %d bytes of RDRAM, %d music voices, %d sfx, AI %d Hz, "
           "effects %s\n",
           after.used - before.used, SOUND_MUSIC_VOICES, SOUND_SFX_VOICES,
           audio_get_frequency(),
           expansion_present() ? "in RDRAM" : "streamed from ROM");
}

void sound_close(void)
{
    sound_stop_music();
    sound_close_player(&sound.cuePlayer);
    sound_close_player(&sound.music);
    if (sound.shortCues) sf64_synth_close(sound.shortCues);
    for (int fx = 0; fx < SoundFx_Count; ++fx)
    {
        if (sound.effect[fx]) wav64_close(sound.effect[fx]);
    }
    for (int id = 0; id < SoundLoop_Count; ++id)
    {
        if (sound.loop[id]) wav64_close(sound.loop[id]);
    }
    if (sound.musicSynth) sf64_synth_close(sound.musicSynth);
    if (sound.bank) sf64_close(sound.bank);
    mixer_close();
    audio_close();
    sound = (Sound){0};
}

bool sound_available(void)
{
    return sound.ready;
}

SoundMusic sound_music_current(void)
{
    return sound.cue;
}

void sound_music(SoundMusic cue)
{
    if (!sound.ready || cue == sound.cue) return;
    sound.cue = cue;
    sound_stop_music();

    if (cue == SoundMusic_Menu)
    {
        // The menu is the one cue that arrives via a warmup: one bar that leads
        // into the theme it hands over to. The two are separate files because
        // MID64 loops whole sequences and has no internal loop point, so a bar
        // that must play once cannot live inside the loop it introduces.
        // This closes whatever sting is still ringing, which is the whole point:
        // arriving at the menu from a finished game means the ending sting is
        // still on this synth, and starting the warmup over it is what asserted.
        mid64player_t *warmup = sound_play_cue(MUSIC_MENU_WARMUP, false);
        if (warmup)
        {
            // Length read from the file rather than written down here, so
            // re-recording the warmup cannot silently desynchronise the
            // handoff -- and converted through the display's real refresh rate,
            // because a PAL console gives out fifty frames a second, not sixty.
            sound.handoff = frames_for_ms(mid64player_get_duration_ms(warmup));
            sound.afterWarmup = SoundMusic_Menu;
            return;
        }
    }

    sound_play_music(cue);
}

void sound_sting(SoundSting sting)
{
    if (!sound.ready) return;
    if (sting <= SoundSting_None || sting >= SoundSting_Count) return;
    if (!stingCues[sting]) return;

    // Cutting whatever is still ringing is deliberate. These land on beats the
    // player caused, and two of them overlapping reads as a mistake rather than
    // as counterpoint. It also cancels a menu warmup, which is correct: a sting
    // means the player has done something the warmup was only introducing.
    if (sound.handoff > 0)
    {
        // The warmup is being cut short, so hand over to the theme now rather
        // than leaving the menu silent once the sting finishes.
        sound_play_music(sound.afterWarmup);
        sound.handoff = 0;
        sound.afterWarmup = SoundMusic_None;
    }
    sound_play_cue(stingCues[sting], false);
}

// The prize ladder runs 1 .. 1,000,000 with a joke 1337 in it. What matters for
// the sting is not the amount but what losing it means, so the boundaries sit
// where the player's feeling changes rather than where the numbers are round.
SoundSting sound_reveal_sting(int prizeValue, bool trash)
{
    if (trash || prizeValue <= 0) return SoundSting_RevealJunk;
    if (prizeValue >= 1000000) return SoundSting_RevealDisaster;
    if (prizeValue >= 100000) return SoundSting_RevealBad;
    if (prizeValue >= 5000) return SoundSting_RevealFine;
    return SoundSting_RevealGood;
}

// Ten thousand, against a ladder that runs from one pound to a million. It is
// above the median prize, so most boards do not hand this out by accident, and
// it is low enough that a decent deal counts. There is nothing to compare
// against -- the rules never work out what the player *could* have had -- so
// this is a judgement about the amount and not a verdict on the play.
#define SOUND_ENDING_GOOD 10000

SoundSting sound_ending_sting(int amount)
{
    return amount >= SOUND_ENDING_GOOD ? SoundSting_Win : SoundSting_Lose;
}

void sound_update(void)
{
    if (!sound.ready) return;

    if (sound.handoff > 0 && --sound.handoff == 0)
    {
        // The warmup is not closed here. It has reached its own end by now and
        // is ringing out on the other synth, where its release tails can sound
        // under the downbeat the theme starts on -- which is what makes the
        // seam read as a bar line rather than as a switch.
        sound_play_music(sound.afterWarmup);
        sound.afterWarmup = SoundMusic_None;
    }
}

static void sound_apply_music_volume(void)
{
    // CC7 on every MIDI channel of both synths. A sequence sets its own
    // expression (CC11) per part, so scaling volume rather than expression
    // leaves the arrangement's internal balance alone.
    const int level = (int)(sound.musicVolume * 127.0f + 0.5f);
    for (int channel = 0; channel < SF64_MIDI_CHANNELS; ++channel)
    {
        if (sound.musicSynth) sf64_synth_set_volume(sound.musicSynth, channel, level);
        if (sound.shortCues) sf64_synth_set_volume(sound.shortCues, channel, level);
    }
}

void sound_set_volume(float music, float effects)
{
    if (music < 0.0f) music = 0.0f;
    if (music > 1.0f) music = 1.0f;
    if (effects < 0.0f) effects = 0.0f;
    if (effects > 1.0f) effects = 1.0f;

    sound.musicVolume = music;
    sound.effectsVolume = effects;
    if (!sound.ready) return;

    sound_apply_music_volume();

    // Loops are already sounding, so they take the new level now rather than
    // at their next start -- which for room tone would be never.
    for (int id = 0; id < SoundLoop_Count; ++id)
    {
        if (sound.looping[id])
        {
            mixer_ch_set_vol(loops[id].channel, effects, effects);
        }
    }
}

float sound_music_volume(void)
{
    return sound.musicVolume;
}

float sound_effects_volume(void)
{
    return sound.effectsVolume;
}

void sound_play(SoundFx fx)
{
    sound_play_at(fx, 1.0f, 1.0f);
}

void sound_play_at(SoundFx fx, float pitch, float volume)
{
    if (!sound.ready) return;
    if (fx <= SoundFx_None || fx >= SoundFx_Count) return;
    wav64_t *wave = sound.effect[fx];
    if (!wave) return;

    // Round-robin, skipping channels still sounding, and falling back to the
    // oldest if they all are. Effects are the cheapest thing in the mix to lose
    // -- MIXER_PRIORITY_SFX is 64 against the music's 192 -- so cutting one
    // short is the correct failure and needs no cleverness.
    int channel = -1;
    for (int attempt = 0; attempt < SOUND_SFX_VOICES; ++attempt)
    {
        const int candidate = SOUND_SFX_FIRST
                              + (sound.nextEffectChannel - SOUND_SFX_FIRST + attempt)
                                    % SOUND_SFX_VOICES;
        if (!mixer_ch_playing(candidate))
        {
            channel = candidate;
            break;
        }
    }
    if (channel < 0) channel = sound.nextEffectChannel;
    sound.nextEffectChannel = SOUND_SFX_FIRST
                              + (channel - SOUND_SFX_FIRST + 1) % SOUND_SFX_VOICES;

    wav64_play(wave, channel);
    // After wav64_play, never before: playing sets the channel's rate from the
    // waveform and would overwrite anything set earlier.
    if (pitch > 0.0f && pitch != 1.0f)
    {
        mixer_ch_set_freq(channel, wave->wave.frequency * pitch);
    }
    const float level = volume * sound.effectsVolume;
    if (level < 1.0f)
    {
        mixer_ch_set_vol(channel, level, level);
    }
}

void sound_loop(SoundLoop which, bool on)
{
    if (!sound.ready) return;
    if (which < 0 || which >= SoundLoop_Count) return;
    if (sound.looping[which] == on) return;
    if (!sound.loop[which]) return;

    sound.looping[which] = on;
    if (on)
    {
        wav64_play(sound.loop[which], loops[which].channel);
        mixer_ch_set_vol(loops[which].channel, sound.effectsVolume, sound.effectsVolume);
    }
    else
    {
        mixer_ch_stop(loops[which].channel);
    }
}

void sound_pump(void)
{
    if (!sound.ready) return;
    mixer_try_play();
}

// The cue and the room tone at the moment the sweep silenced them, so that
// putting them back does not need the screens to be asked.
static SoundMusic suspendedCue = SoundMusic_None;
static bool suspendedRoom = false;
static bool suspended = false;

void sound_suspend(bool silent)
{
    if (!sound.ready || silent == suspended) return;
    suspended = silent;

    if (silent)
    {
        suspendedCue = sound.cue;
        suspendedRoom = sound.looping[SoundLoop_Room];
        sound_music(SoundMusic_None);
        sound_close_player(&sound.cuePlayer);
        for (int id = 0; id < SoundLoop_Count; ++id) sound_loop((SoundLoop)id, false);
        for (int ch = SOUND_SFX_FIRST; ch < SOUND_SFX_FIRST + SOUND_SFX_VOICES; ++ch)
        {
            mixer_ch_stop(ch);
        }
        return;
    }

    sound_loop(SoundLoop_Room, suspendedRoom);
    sound_music(suspendedCue);
}
