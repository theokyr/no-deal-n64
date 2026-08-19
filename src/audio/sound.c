#include <libdragon.h>
#include "sound.h"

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

    mid64player_t *warmup;
    // One slot each, reloaded on demand. The files are hundreds of bytes and
    // the bank they play through is already open, so loading one is cheap --
    // and keeping eleven stings resident to avoid it would buy nothing.
    mid64player_t *music;
    mid64player_t *sting;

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

static void sound_stop_music(void)
{
    sound_close_player(&sound.warmup);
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

    sound.ready = true;

    heap_stats_t after;
    sys_get_heap_stats(&after);
    // The requested rate and the achieved one are not the same number. The AI
    // divides the video clock, so it can only land on certain frequencies, and
    // an emulator paced by its own audio device cares about the difference.
    debugf("sound: ready, %d bytes of RDRAM, %d voices, AI %d Hz, warmup %lu ms\n",
           after.used - before.used, SOUND_MUSIC_VOICES, audio_get_frequency(),
           sound.warmup ? mid64player_get_duration_ms(sound.warmup) : 0);
}

void sound_close(void)
{
    sound_stop_music();
    sound_close_player(&sound.warmup);
    sound_close_player(&sound.music);
    sound_close_player(&sound.sting);
    if (sound.shortCues) sf64_synth_close(sound.shortCues);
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
        sound.warmup = mid64player_load(MUSIC_MENU_WARMUP);
        if (sound.warmup)
        {
            // Length read from the file rather than written down here, so
            // re-recording the warmup cannot silently desynchronise the
            // handoff -- and converted through the display's real refresh rate,
            // because a PAL console gives out fifty frames a second, not sixty.
            sound.handoff = frames_for_ms(mid64player_get_duration_ms(sound.warmup));
            sound.afterWarmup = SoundMusic_Menu;
            mid64player_set_loop(sound.warmup, false);
            mid64player_play(sound.warmup, sf64_synth_midi_target(sound.shortCues));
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
    // as counterpoint.
    sound_close_player(&sound.sting);
    sound.sting = mid64player_load(stingCues[sting]);
    if (!sound.sting)
    {
        debugf("sound: missing %s\n", stingCues[sting]);
        return;
    }
    mid64player_set_loop(sound.sting, false);
    mid64player_play(sound.sting, sf64_synth_midi_target(sound.shortCues));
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

void sound_pump(void)
{
    if (!sound.ready) return;
    mixer_try_play();
}
