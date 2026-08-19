#ifndef SOUND_H
#define SOUND_H

#include <stdbool.h>

// The sound layer. Everything the game makes a noise with goes through here,
// so that src/logic/ stays platform-independent and no screen talks to the
// mixer directly. See docs/v2-audio.md for the design and the channel budget.

// The mixer's thirty-two channels, divided up once. Music polyphony, sound
// effects and loops all draw from the same pool, so the split is a decision
// rather than an accident -- and the groups are contiguous because a per-bus
// volume has to be applied channel by channel.
// A voice is a REGION, not a note. SF64 starts every region of a preset that
// matches the key as part of one note, so a layered instrument costs more than
// one voice per note -- the overdriven guitar in this bank resolves to two
// instruments, which turns a thirteen-note peak into a twenty-two-voice one.
// Reserving sixteen for it stole voices, and what it stole was the drums:
// snare hits went missing on hardware, which is how this was found.
#define SOUND_CHANNELS          32
#define SOUND_MUSIC_FIRST        0
#define SOUND_MUSIC_VOICES      24   // measured peak is 22; see tools/ notes
#define SOUND_STING_FIRST       24
#define SOUND_STING_VOICES       4   // the warmup peaks at four, unlayered
#define SOUND_CH_ROOM           28   // studio tone, always on
#define SOUND_CH_RING           29   // the banker's telephone
#define SOUND_SFX_FIRST         30
#define SOUND_SFX_VOICES         2   // NOT ENOUGH -- see below
// That leaves two channels for sound effects, which is not a working budget and
// is written here rather than discovered in A3. Something has to give when the
// effects land, and the options are known: drop the guitar's second layer in
// the bank (halving the most expensive part), let music steal from itself --
// MIXER_PRIORITY_SFX is 64 against MIXER_PRIORITY_MUSIC's 192, so the mixer
// already prefers to sacrifice an effect -- or accept fewer music voices during
// gameplay than on the menu. Measuring which sounds worst is the work, not
// picking a number now.
//
// Note also that a stereo waveform occupies two consecutive channels and it is
// forbidden to touch the second one, so keep every effect mono.

typedef enum
{
    SoundMusic_None = 0,
    SoundMusic_Menu,        // the warmup once, then the theme on a loop
    SoundMusic_Count
} SoundMusic;

// Brings up the AI, the mixer, the instrument bank and the sequences. Safe to
// call when the assets are missing: everything below then does nothing, and the
// game runs silently rather than not at all.
void sound_init(void);
void sound_close(void);

// Once a frame, from game_update: advances the music state machine.
void sound_update(void);

// Several times a frame, from the frame loop. Feeds the audio hardware; one
// call per frame is not enough once Tiny3D is drawing, because the mixer is an
// rspq overlay competing with t3d's microcode. See docs/v2-audio.md section 8.
void sound_pump(void);

// Switches music. Asking for the cue that is already playing does nothing, so a
// screen may call this from its init unconditionally and sub-screens that say
// nothing inherit whatever is playing.
void sound_music(SoundMusic cue);
SoundMusic sound_music_current(void);

// False when the bank or the sequences did not load.
bool sound_available(void);

#endif
