#ifndef DEVLINK_H
#define DEVLINK_H

#include <stdbool.h>

// The development link: rebooting the console into the flashcart's own menu on
// a command sent down the USB cable, so a new build can be uploaded without
// anyone walking over to the console.
//
// Why this exists. Uploading a ROM to an EverDrive64 X7 requires the cart to be
// sitting at its own menu, which until now meant a hand on the console for
// every build -- and hardware is the only place this game's frame times mean
// anything (AGENTS.md, "The emulator is not a performance reference"). One
// measurement is cheap; forty of them, one per rebuild, is what actually stops
// the work.
//
// What it is not: the cartridge cannot reset the console. Nothing on the cart
// slot lets it, which is why krikzz's own usb64 has no reset command and why
// even the SummerCart64 -- modern, open, and much better documented -- says of
// its `--reboot` flag "requires specific support in the running game". This is
// that support. It is cooperative by nature: it works because the ROM agrees to
// reboot itself, so a ROM that is not running any more cannot be reached.
//
// The mechanism, from krikzz's published register documentation:
//
//   1. Unlock the cart registers (REG_KEY = 0xAA55).
//   2. Set REG_SYS_CFG bit 0, which krikzz calls BROM_ON and libcart calls
//      SDRAM_OFF -- two names for the same bit, and both are accurate: the
//      cart's own bootloader ROM replaces our ROM in the cartridge window.
//   3. Run the console's boot handoff by hand -- copy the bootloader's IPL3
//      out of the cartridge window into RSP DMEM and jump to it, with the
//      register state the CPU has at power-on.
//
// Step 3 is the one that is reproduced here from the documented contract rather
// than borrowed: krikzz's reference implementation of it is GPLv3 and this
// project is MIT (LICENSE.md), so it could not be copied even though it is the
// obvious thing to copy.
//
// Verified on hardware (EverDrive64 X7, PAL console): reboot to the cart menu,
// upload, and boot, with no hands on the console. See docs/devlink.md.
//
// It cost one hang to get there, and the cause is worth keeping in view because
// nothing about it is obvious: libdragon replaces the console's IPL3 with its
// own, and that one does not fill the legacy boot information block at
// 0x80000300 unless it was built in COMPAT mode. The handoff read osTvType from
// there, got whatever RDRAM happened to hold, and handed the cart's bootloader a
// garbage TV type -- no video, no menu, power cycle. devlink_reboot_to_menu()
// now writes that block itself.

// Set by the build (`make DEVLINK=0`). At zero the reboot path is not compiled
// at all rather than merely disabled, so a ROM built that way has no code in it
// that can hand the console to anything else.
#ifndef NODEAL_DEVLINK
#define NODEAL_DEVLINK 1
#endif

// Whether an EverDrive64 X-series cart was found and the reboot path is
// therefore usable. False on every other cart, on emulators, and on a bare
// console -- in which case devlink_poll() does nothing at all.
bool devlink_available(void);

// Detect the cart and arm the stall watchdog. Call once at boot, after
// debug_init_usblog(), which is what brings up the USB stack this shares.
void devlink_init(void);

// Called once per frame from the main loop. Two jobs: read any command the
// host has sent, and tell the watchdog the frame loop is still alive.
void devlink_poll(void);

// Reboot into the cart's menu. Does not return -- on success because the
// console is executing the cart's bootloader by the time it would have, and on
// failure because there is nothing sensible left to return to.
void devlink_reboot_to_menu(void) __attribute__((noreturn));

#endif // DEVLINK_H
