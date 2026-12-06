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
// one voice per note. The overdriven guitar shipped as two stacked layers,
// which turned a thirteen-note peak into a twenty-two-voice one; reserving
// sixteen for that stole voices, and what it stole was the drums, so snare hits
// went missing on hardware. The bank now keeps one layer per preset
// (MAX_LAYERS in assets/music/bank.recipe) and the peak is thirteen again.
//
// Sixteen rather than thirteen because a cue that opens on a fuller chord than
// the menu theme should not have to steal, and three spare voices are cheaper
// than finding out in a living room that it did.
#define SOUND_CHANNELS          32
#define SOUND_MUSIC_FIRST        0
#define SOUND_MUSIC_VOICES      16   // measured peak 13, one layer per preset
#define SOUND_STING_FIRST       16
#define SOUND_STING_VOICES       6   // short musical cues over the music
#define SOUND_CH_ROOM           22   // studio tone, always on
#define SOUND_CH_RING           23   // the banker's telephone
#define SOUND_SFX_FIRST         24
#define SOUND_SFX_VOICES         7   // round-robin one-shot pool
// Channel 31 is deliberately left free: a stereo waveform occupies two
// consecutive channels and it is forbidden to touch the second one until it
// stops, so nothing may be assigned there. Keep every effect mono regardless.
//
// If the pool is ever oversubscribed the mixer sacrifices an effect rather than
// the music, because MIXER_PRIORITY_SFX is 64 against MIXER_PRIORITY_MUSIC's
// 192. That is the right way round and is why the pool can be small.

// Long cues. One plays at a time, on its own synth, and all of them loop except
// the ones that exist to cover a timed beat.
typedef enum
{
    SoundMusic_None = 0,
    SoundMusic_Menu,        // the warmup once, then the theme on a loop
    SoundMusic_Board,       // under the grid, for most of the game
    SoundMusic_Banker,      // the cutaway, over the offer delay
    SoundMusic_Offer,       // under the deal / no deal decision
    SoundMusic_Final,       // the player's own case, opening
    SoundMusic_Count
} SoundMusic;

// Short one-shot musical cues, played over whatever music is running. These
// share one synth and one player slot: the previous one is closed before the
// next is loaded, which is safe because mid64player_close does its work
// synchronously (mid64.c) while mid64player_stop defers it.
typedef enum
{
    SoundSting_None = 0,
    SoundSting_Commit,          // the player's case is chosen
    SoundSting_RevealJunk,      // a joke item
    SoundSting_RevealGood,      // a small amount gone: good news
    SoundSting_RevealFine,      // a middling amount
    SoundSting_RevealBad,       // a large amount gone
    SoundSting_RevealDisaster,  // the million
    SoundSting_OfferLands,      // the banker's number appears
    SoundSting_Deal,
    SoundSting_NoDeal,
    SoundSting_Win,
    SoundSting_Lose,
    SoundSting_Count
} SoundSting;

// One-shot sound effects. Twelve samples cover about thirty cues because pitch
// does the work extra recordings would: the same click is a cursor moving, a
// menu confirming and a board sliding, three semitones apart.
typedef enum
{
    SoundFx_None = 0,
    SoundFx_Tick,       // cursor
    SoundFx_Blip,       // confirm, tentative pick
    SoundFx_Thunk,      // back, cancel
    SoundFx_Latch,      // a case unlatched, a button pressed
    SoundFx_Hinge,      // a lid falling open
    SoundFx_Pop,        // the prize emerging
    SoundFx_Strike,     // a value struck off the board
    SoundFx_Gasp,       // the crowd, badly
    SoundFx_Cheer,      // the crowd, well
    SoundFx_Count
} SoundFx;

// Sounds that are true for a while rather than events. These get a channel each
// and are driven by level -- start them when the condition becomes true, stop
// them the first frame it is not.
typedef enum
{
    SoundLoop_Room = 0, // studio tone, running from boot
    SoundLoop_Ring,     // the banker's telephone
    SoundLoop_Count
} SoundLoop;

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

// Plays a one-shot over the music, cutting any sting still sounding. Edge
// triggered: call it at the moment the thing happens, not while it is true.
void sound_sting(SoundSting sting);

// Picks the reveal sting for a prize, given what the rules hold for that box:
// a money value in `prizeValue`, or 0 with `trash` true for a joke item. The
// tiers are inverted on purpose -- a revealed case is removed from the board,
// so a large amount is bad news. See docs/v2-audio.md section 4.
SoundSting sound_reveal_sting(int prizeValue, bool trash);

// Picks the ending sting from what the player actually walks away with, which
// is the only thing that makes an ending happy or sad. The rules' own outcome
// flag cannot answer it: taking the deal is not losing, and keeping a case that
// held a rubber duck is not winning.
SoundSting sound_ending_sting(int amount);

// Plays a one-shot at its natural pitch and full volume.
void sound_play(SoundFx fx);

// The same, pitched and levelled. `pitch` multiplies the sample's own rate, so
// 2.0 is an octave up and 0.5 an octave down; `volume` is 0..1. This is the
// whole reason the bank is twelve samples and not thirty.
void sound_play_at(SoundFx fx, float pitch, float volume);

// Starts or stops a looping sound. Idempotent, so it can be called every frame
// from whatever already knows whether the condition holds.
void sound_loop(SoundLoop which, bool on);

// Mix levels, 0..1 each, applied immediately and to anything already sounding.
//
// The mixer's own master (mixer_set_vol) is a single scalar across every
// channel, so two independent sliders cannot come from it. Music is scaled
// through the synths' MIDI channel volumes and effects through the channels
// they play on, which is the whole reason the channel budget in this header is
// laid out as contiguous ranges.
void sound_set_volume(float music, float effects);
float sound_music_volume(void);
float sound_effects_volume(void);

// False when the bank or the sequences did not load.
bool sound_available(void);

// Silences everything, and puts it back.
//
// This exists for the profiler's sweep and for nothing else. A sounding voice
// costs real time every frame -- the bank streams from the cartridge and the
// mixer runs on the same RSP as the renderer -- and how many voices are
// sounding depends on which bar of the arrangement is playing. So each step of
// a sweep was sampling a different part of the music, which moved its numbers
// by more than most of the things the sweep is trying to measure. Silence makes
// the table comparable; a step that turns the sound back on is what prices it.
void sound_suspend(bool silent);

#endif
