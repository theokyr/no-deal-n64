#ifndef EXPANSION_H
#define EXPANSION_H

#include <stdbool.h>

// The Expansion Pak, and an honest account of what it is worth to this game.
//
// It is worth saying plainly, because the obvious guess is wrong. A console
// session with the profiler in src/perf.h found this game to be fill-rate
// bound: the RDP is busy for four fifths of the frame and the studio shell is
// eight triangles and the most expensive thing in it. Four more megabytes of
// RDRAM do not make the RDP draw a pixel faster, and the game fits in four
// megabytes with room to spare -- so the pak is not a performance feature here
// and nothing in this file pretends otherwise.
//
// What it does buy is the one place the game trades memory for cartridge
// traffic: sound effects and the two continuous loops stream from ROM while
// they sound, and the studio tone streams for as long as the console is on.
// With eight megabytes they are held in RDRAM instead. See src/audio/sound.c.
//
// It also buys something for free that nothing here has to arrange: libdragon
// allocates the Z-buffer from the top of the heap specifically to keep it away
// from the framebuffers, and on an eight megabyte machine that is a different
// RDRAM chip rather than a different corner of the same one.

bool expansion_present(void);

// Total RDRAM in bytes, as the console reports it: 4 MiB, or 8 with the pak.
int expansion_memory_bytes(void);

// One line to the log naming the memory configuration and what the heap has
// taken. Every performance number this game has was measured on some machine
// or other, and this is what makes a number attributable to one.
void expansion_report(const char *when);

#endif // EXPANSION_H
