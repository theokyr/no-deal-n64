#ifndef EXPANSION_H
#define EXPANSION_H

#include <stdbool.h>

// The Expansion Pak, and an honest account of what it is worth here.
//
// The game fits in four megabytes with room to spare -- the set, every model,
// every texture, three fonts and the instrument bank together are well under
// half of it. So the pak buys no content that was being left out, and it makes
// nothing about the picture better: a console session established that this
// frame is spent in the RDP, and RDRAM capacity is not something the RDP wants
// more of. Anyone who comes looking for a headline feature here will not find
// one, and that is worth writing down so nobody looks twice.
//
// What it does buy is one real thing, and it is a frame-time thing rather than
// a capacity one. Every sound in this game streams off the cartridge while it
// plays, because libdragon's preloading path allocates a buffer whose total
// size has to land on a sixteen-byte boundary and an arbitrary recording
// dropped into assets/sfx/ cannot be relied on to make it -- the long note in
// src/audio/sound.c is where that was found out the first time. Preloading
// trades RDRAM for a sample that is already in memory when the mixer asks for
// it, and with eight megabytes there is no reason not to spend it.
//
// So: with a pak, sounds live in RDRAM. Without one, they stream, exactly as
// they did. The game plays identically either way, which is the point -- this
// is an optional pak, not a required one.

// Whether the console has 8 MiB rather than 4.
bool expansion_present(void);

// Says what the machine has and what the heap has taken, at a named point in
// the boot. Called before and after the assets load, because "this game fits in
// four megabytes" is the reason there is no other Expansion Pak feature, and a
// claim like that should be checkable in a log rather than remembered from a
// session.
void expansion_report(const char *stage);

// For the overlay: total RDRAM and how much of it the heap has handed out.
int expansion_ram_kib(void);
int expansion_heap_used_kib(void);

#endif // EXPANSION_H
