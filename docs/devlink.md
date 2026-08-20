# The development link: uploading without touching the console

Hardware is the only place this game's frame times mean anything — `ares` is
about 1.6× optimistic and the error runs the wrong way, so a change that touches
rendering or audio is not verified until it has run on a console
(`docs/v2-presentation.md`). The cost of that was never the measuring. It was
that uploading to an EverDrive64 X7 requires the cart to be sitting at its own
menu, so every build meant standing up and pressing reset.

This is the way around that. The ROM listens on the same USB cable that already
carries its `debugf()` output, and the word `reboot` sends the console back to
the cart menu, where the next build can be uploaded.

```bash
make deploy                         # build, reboot to the menu, upload
make deploy DEPLOY_FLAGS=--log-seconds=20   # ...and then watch it run
make deploy-doctor                  # check the host has what it needs
tools/deploy.py --reboot-only       # just get back to the menu
tools/deploy.py --probe             # is there anything for the reboot to boot?
```

Nothing else is needed on the host: UNFLoader's bare mode (`-b`) forwards each
line of its stdin to the ROM, so typing `reboot` into an attached UNFLoader
window does exactly the same thing.

## Status: verified on hardware

Tested end to end on an EverDrive64 X7 in a PAL console: a running game was
rebooted to the cart menu from the host, a new build uploaded, and the game
started again, with nobody touching the console. `make deploy` is that whole
cycle.

### The bug it cost to get there

The first attempt tore the game down correctly — the video signal stopped, so
the command was received and the teardown ran — and then hung before reaching
the cart menu.

The cause is specific to this project and worth knowing about for anything else
that reaches below libdragon. **libdragon replaces the console's IPL3 with its
own, and that one does not fill the legacy boot information block at
`0x80000300` unless it is built in `COMPAT` mode** — it keeps the same
information in DMEM instead (`boot/ipl3.c`). The handoff read `osTvType` out of
that block, got whatever RDRAM happened to be holding, and handed the cart's
bootloader a garbage TV type. No video, no menu, power cycle.
`devlink_reboot_to_menu()` now writes the whole block itself before jumping.

The `probe` command below is what turned the second attempt from a guess into a
measurement, and it is worth using before betting a console on any change to
this path.

### Diagnosis, in order

1. **Does the ROM see the cart?** Attach with `UNFLoader -b -d` and look for
   `devlink: EverDrive64 X7 ready`. If it is absent, nothing else will work —
   check `usb_getcart()` first, then the `EDID` value the ROM prints.

2. **Is there anything to boot?** `tools/deploy.py --probe`. This sets the
   bootloader-ROM bit, reads the first eight words of the cartridge window, puts
   the bit back and reports — all without jumping anywhere, so the game keeps
   running either way. A healthy X7 answers:

   ```
   devlink:   +00  80371240 0000000F 80000400 00001444
   devlink:   +10  DBD79542 0A528ADC 00000000 00000000
   devlink: probe OK -- that is an N64 ROM header, the reboot has something to boot
   ```

   `80371240` is the N64 ROM magic and `80000400` the entry point. If the magic
   is missing, the bootloader-ROM bit is not doing what the reboot assumes and
   sending `reboot` will hang the console.

3. **Black screen, no menu.** The reboot ran and the handoff did not. Check the
   boot information block first — that is what went wrong once already. After
   that, `CIC_SEED_6102` in `src/devlink.c`: the seed the boot code checks its
   checksum against has to match the CIC the cart presents, and a mismatch halts
   it exactly like this. `0x3F` is verified on an X7; the other seeds are listed
   beside it.

4. **The menu appears but the upload fails.** Raise `--wait`. Five seconds is a
   guess at how long the cart's OS takes to boot and mount the SD card, and the
   cost of guessing low is an upload that fails in a way that looks like a
   hardware fault.

5. **It works once and then stops.** The register block has to stay unlocked for
   libdragon's own USB code to keep working. Nothing here locks it, but check
   that first if `debugf()` output dies after a deploy.

### A host-side trap worth not rediscovering

UNFLoader's bare-mode input thread sleeps 500 ms before its first read of stdin,
and autodetects the cart after that. A command piped in and closed immediately
reaches a session that is not listening yet, and the whole thing exits having
done nothing — which looks exactly like a ROM that ignored the command. That
cost one confusing round trip. `tools/deploy.py` types its lines with pauses
instead, which is what `STARTUP_GRACE` and `COMMAND_GRACE` are for.

## How it works

Three steps, from krikzz's published register documentation for the X-series
(`~/src/extern/ed64-x-pub`, GPLv3 — read, not copied; see below):

1. Unlock the cart registers (`REG_KEY` ← `0xAA55`). libdragon's own `usb.c`
   has already done this during `debug_init_usblog()`, so this is belt and
   braces.
2. Set bit 0 of `REG_SYS_CFG`. krikzz calls it `BROM_ON` and libcart calls it
   `SDRAM_OFF`; both names are accurate, because the effect is that the cart's
   own bootloader ROM replaces this game in the cartridge window.
3. Perform the console's boot handoff by hand — copy the bootloader's IPL3 out
   of the cartridge window into RSP DMEM and jump to it with the register state
   the CPU has at power-on. This is the same thing the cart's menu does in
   reverse every time it launches a game.

Step 3 is reproduced from the documented boot contract rather than borrowed.
krikzz's reference implementation of it is GPLv3 and this project is MIT
(`LICENSE.md`), so it could not be copied even though it is the obvious thing
to copy.

### The stall watchdog

The frame loop calls `devlink_poll()` once per frame, and that is where the
command is normally read. But the one hang this game has actually produced is a
wedged RDP, which leaves the CPU alive and blocked in `display_get()` forever —
and a frame loop that is not running cannot read a reboot command.

So `devlink_init()` also registers a VI interrupt handler that watches a
heartbeat the frame loop bumps. If the heartbeat stops for a second, the
interrupt starts reading USB itself. It deliberately does *not* do this all the
time: reading USB is PI traffic, and so is every sound this game makes, and
starting a transfer from an interrupt while the frame loop is halfway through
one of its own would corrupt both — every frame, in exchange for nothing.

This does not cover a crash loop or anything that leaves interrupts disabled.
Those still need the power switch.

## What this is not

**The cartridge cannot reset the console.** Nothing on the cart slot lets it,
which is why krikzz's own `usb64` has no reset command, and why even the
SummerCart64 — modern, open, and far better documented — says of its `--reboot`
flag "requires specific support in the running game". Every flashcart solves
this the same cooperative way, and it means a ROM that is not running any more
cannot be reached. For that case the options are the console's own reset button
or a switched socket, and neither of them is software.

## Building without it

```bash
make DEVLINK=0
```

At zero the reboot path is not compiled at all rather than merely disabled: a
ROM built that way contains no code that can hand the console to anything else.
Verified by checking that `devlink_reboot_to_menu` is absent from the linked
ELF.
