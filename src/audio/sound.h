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
#define SOUND_CHANNELS          32
#define SOUND_MUSIC_FIRST        0
#define SOUND_MUSIC_VOICES      16   // polyphony for the MID64 sequence
#define SOUND_STING_FIRST       16
#define SOUND_STING_VOICES       6   // short musical cues over the music
#define SOUND_CH_ROOM           22   // studio tone, always on
#define SOUND_CH_RING           23   // the banker's telephone
#define SOUND_SFX_FIRST         24
#define SOUND_SFX_VOICES         7   // round-robin one-shot pool
// Channel 31 is deliberately left free: a stereo waveform occupies two
// consecutive channels and it is forbidden to touch the second one.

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
