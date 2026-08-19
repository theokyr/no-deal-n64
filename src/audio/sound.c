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
#define MUSIC_MENU_THEME  "rom:/menu_main.mid64"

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
    sf64_synth_t *music;    // the looping theme
    sf64_synth_t *shortCues;  // one-shot musical cues: the warmup, and stings

    mid64player_t *warmup;
    mid64player_t *theme;

    SoundMusic cue;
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

static void sound_stop_music(void)
{
    if (sound.warmup) mid64player_stop(sound.warmup);
    if (sound.theme) mid64player_stop(sound.theme);
    sound.handoff = 0;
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
    sound.music = sf64_synth_create(sound.bank);
    sf64_synth_set_mode(sound.music, SF64_MODE_GM1);
    sf64_synth_set_channels(sound.music, SOUND_MUSIC_FIRST, SOUND_MUSIC_VOICES,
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

    sound.warmup = mid64player_load(MUSIC_MENU_WARMUP);
    sound.theme = mid64player_load(MUSIC_MENU_THEME);
    if (!sound.warmup || !sound.theme)
    {
        debugf("sound: menu music missing (warmup %p, theme %p)\n",
               (void *)sound.warmup, (void *)sound.theme);
    }
    if (sound.theme) mid64player_set_loop(sound.theme, true);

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
    if (sound.warmup) mid64player_close(sound.warmup);
    if (sound.theme) mid64player_close(sound.theme);
    if (sound.shortCues) sf64_synth_close(sound.shortCues);
    if (sound.music) sf64_synth_close(sound.music);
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

    if (cue == SoundMusic_Menu && sound.warmup && sound.theme)
    {
        // The warmup is one bar and leads into the theme. Its length is read
        // from the file rather than written down here, so re-recording it does
        // not silently desynchronise the handoff.
        sound.handoff = frames_for_ms(mid64player_get_duration_ms(sound.warmup));
        mid64player_set_loop(sound.warmup, false);
        mid64player_play(sound.warmup, sf64_synth_midi_target(sound.shortCues));
    }
}

void sound_update(void)
{
    if (!sound.ready) return;

    if (sound.handoff > 0 && --sound.handoff == 0)
    {
        // The warmup is not stopped here. It has reached its own end by now and
        // is winding itself up on the other synth, where its release tails can
        // ring under the downbeat the theme starts on -- which is what makes
        // the seam sound like a bar line rather than a switch.
        mid64player_play(sound.theme, sf64_synth_midi_target(sound.music));
    }
}

void sound_pump(void)
{
    if (!sound.ready) return;
    mixer_try_play();
}
