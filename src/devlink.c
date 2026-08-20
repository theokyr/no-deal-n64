#include "devlink.h"

#if NODEAL_DEVLINK

#include <libdragon.h>
#include <usb.h>

// The command the host sends. UNFLoader's debug mode (`-d`) sends whatever you
// type at its console as a DATATYPE_TEXT packet, so this needs no special host
// tool -- typing `reboot` into the UNFLoader window is the whole protocol.
// tools/deploy.py sends the same word non-interactively.
#define DEVLINK_COMMAND "reboot"

// A second command that answers the question the reboot bets the console on:
// with the bootloader-ROM bit set, is there actually a ROM in the cartridge
// window to boot? It reports what it sees and puts everything back, so it costs
// nothing to be wrong about.
#define DEVLINK_PROBE_COMMAND "probe"

// What the first word of an N64 ROM reads as, big-endian and native.
#define N64_ROM_MAGIC 0x80371240

// How long the frame loop has to be silent before the watchdog starts reading
// USB from the VI interrupt instead. One second: long enough that no ordinary
// hitch reaches it, short enough to be worth waiting through.
#define DEVLINK_STALL_FRAMES 60

// Longest command accepted. Anything past this is skipped rather than read,
// which keeps a long line from being mistaken for a short one.
#define DEVLINK_CMD_MAX 32

// --- EverDrive64 X-series registers -----------------------------------------
// Physical PI addresses -- io_read/io_write take those directly. libdragon's
// own usb.c already unlocked these registers during debug_init_usblog() and
// leaves them unlocked, which is why nothing here locks them again: usb.c
// keeps using them for every debugf() that follows.
#define EDX_REG_EDID    0x1F800014  // hardware revision, readable once unlocked
#define EDX_REG_SYS_CFG 0x1F808000  // bit 0: bootloader ROM on / cart SDRAM off
#define EDX_REG_KEY     0x1F808004  // 0xAA55 unlocks the block above

#define EDX_KEY_UNLOCK  0xAA55
#define EDX_SYS_CFG_BROM 0x0001

#define EDX_ID_X7       0xED640013
#define EDX_ID_X5       0xED640014

// --- Console registers touched on the way out -------------------------------
// MI_MASK, SP_STATUS, SP_DMA_BUSY, VI_CTRL and PI_STATUS come from libdragon
// (mi.h, rsp.h, vi.h, dma.h) and are already uncached pointers. Only the ones
// libdragon has no name for are spelled out here.
#define MI_WMASK_CLR_ALL (MI_WMASK_CLR_DP | MI_WMASK_CLR_PI | MI_WMASK_CLR_VI | \
                          MI_WMASK_CLR_AI | MI_WMASK_CLR_SI | MI_WMASK_CLR_SP)

#define DEVLINK_AI_CONTROL ((volatile uint32_t *)0xA4500008)
#define DEVLINK_AI_STATUS  ((volatile uint32_t *)0xA450000C)

// PI_STATUS on write: bit 0 resets the controller, bit 1 clears its interrupt.
#define DEVLINK_PI_WSTATUS_RESET 0x00000003

#define DEVLINK_PI_BSD_DOM1_LAT ((volatile uint32_t *)0xA4600014)
#define DEVLINK_PI_BSD_DOM1_PWD ((volatile uint32_t *)0xA4600018)
#define DEVLINK_PI_BSD_DOM1_PGS ((volatile uint32_t *)0xA460001C)
#define DEVLINK_PI_BSD_DOM1_RLS ((volatile uint32_t *)0xA4600020)

// The cartridge window and RSP DMEM, as the CPU sees them uncached. IPL3 lives
// at offset 0x40 of a ROM and is 0xFC0 bytes long -- the rest of the first
// 4 KiB of the ROM header.
#define BROM_IPL3       ((volatile const uint32_t *)0xB0000040)
#define DMEM_IPL3       ((volatile uint32_t *)0xA4000040)
#define IPL3_WORDS      (0xFC0 / 4)

// CIC-NUS-6102's seed, which is what the boot code checks its own checksum
// against. Verified on an X7: the cart presents a 6102 and boots with this.
// If this ever has to change for other hardware, the other seeds are 0x78 for
// 6103, 0x91 for 6105, 0x85 for 6106 and 0xDD for 5167.
#define CIC_SEED_6102   0x3F

static bool devlinkReady = false;

// Bumped by the frame loop, watched by the VI interrupt. Not atomic and does
// not need to be: one writer, one reader, and the reader only cares whether it
// changed.
static volatile uint32_t devlinkHeartbeat = 0;
static volatile uint32_t devlinkLastSeen = 0;
static volatile int devlinkStalledFrames = 0;

bool devlink_available(void)
{
    return devlinkReady;
}

// --- Reading the command ----------------------------------------------------

typedef enum
{
    DevlinkCmd_None = 0,
    DevlinkCmd_Reboot,
    DevlinkCmd_Probe,
} DevlinkCmd;

static bool devlink_word_is(const char *cmd, const char *word, int wordLen)
{
    for (int i = 0; i < wordLen; ++i)
    {
        if (cmd[i] != word[i]) return false;
    }

    // Only a whole word counts, so that a longer command starting with the
    // same letters is not one keystroke away from rebooting the console.
    char tail = cmd[wordLen];
    return tail == '\0' || tail == '\n' || tail == '\r' || tail == ' ';
}

// Reads one pending USB packet, if there is one, and says which command it was.
// Everything else is read and dropped: nothing else in this ROM listens on USB,
// and a packet left unread stays at the head of the queue and hides every
// packet behind it.
static DevlinkCmd devlink_take_command(void)
{
    unsigned long header = usb_poll();
    if (header == 0) return DevlinkCmd_None;

    int size = (int)USBHEADER_GETSIZE(header);
    char cmd[DEVLINK_CMD_MAX];

    int take = size;
    if (take > (int)sizeof(cmd) - 1) take = (int)sizeof(cmd) - 1;
    if (take < 0) take = 0;

    if (take > 0) usb_read(cmd, take);
    cmd[take] = '\0';
    if (size > take) usb_skip(size - take);

    if (devlink_word_is(cmd, DEVLINK_COMMAND, sizeof(DEVLINK_COMMAND) - 1))
        return DevlinkCmd_Reboot;
    if (devlink_word_is(cmd, DEVLINK_PROBE_COMMAND, sizeof(DEVLINK_PROBE_COMMAND) - 1))
        return DevlinkCmd_Probe;

    return DevlinkCmd_None;
}

// --- The probe --------------------------------------------------------------

// Sets the bootloader-ROM bit, reads the start of the cartridge window, puts the
// bit back, and says what it saw. The reboot below bets the console on there
// being a bootable ROM behind that bit; this asks, for the price of nothing.
//
// Interrupts are off for the window where the bit is set because the cartridge
// is where every sound in this game streams from, and for those few microseconds
// the cartridge is a different device.
static void devlink_probe(void)
{
    uint32_t words[8];

    disable_interrupts();
    dma_wait();

    io_write(EDX_REG_KEY, EDX_KEY_UNLOCK);
    io_write(EDX_REG_SYS_CFG, EDX_SYS_CFG_BROM);

    for (int i = 0; i < 8; ++i)
    {
        words[i] = io_read(0x10000000 + i * 4);
    }

    io_write(EDX_REG_SYS_CFG, 0);
    enable_interrupts();

    debugf("devlink: probe of the bootloader window:\n");
    for (int i = 0; i < 8; i += 4)
    {
        debugf("devlink:   +%02X  %08lX %08lX %08lX %08lX\n", i * 4,
               (unsigned long)words[i], (unsigned long)words[i + 1],
               (unsigned long)words[i + 2], (unsigned long)words[i + 3]);
    }

    if (words[0] == N64_ROM_MAGIC)
    {
        debugf("devlink: probe OK -- that is an N64 ROM header, the reboot has "
               "something to boot\n");
    }
    else
    {
        debugf("devlink: probe FAILED -- no ROM header (expected %08lX). The "
               "bootloader-ROM bit does not do what the reboot assumes; do not "
               "send \"%s\".\n",
               (unsigned long)N64_ROM_MAGIC, DEVLINK_COMMAND);
    }
}

// --- The stall watchdog -----------------------------------------------------

// Why this is not simply "poll USB from the VI interrupt every frame": reading
// USB is PI traffic, and so is every sound this game makes -- the sample data
// streams off the cartridge as it plays. Starting a transfer from an interrupt
// while the frame loop is halfway through one of its own is a way to corrupt
// both, every frame, in exchange for nothing: when the frame loop is healthy it
// polls USB itself perfectly well.
//
// So the interrupt only takes over when the frame loop has provably stopped --
// which is exactly the case worth covering. A wedged RDP leaves the CPU alive
// and blocked in display_get() forever (AGENTS.md, and it is the one hang this
// game has actually produced), and nothing is competing for the PI at that
// point because the thing that would have been is the loop that is stuck.
static void devlink_vi_watchdog(void)
{
    if (devlinkHeartbeat != devlinkLastSeen)
    {
        devlinkLastSeen = devlinkHeartbeat;
        devlinkStalledFrames = 0;
        return;
    }

    if (devlinkStalledFrames < DEVLINK_STALL_FRAMES)
    {
        ++devlinkStalledFrames;
        return;
    }

    // Only the reboot is honoured from here. The probe reports over USB, and
    // this is interrupt context with a frame loop that has stopped answering --
    // not the place to start a conversation.
    if (devlink_take_command() == DevlinkCmd_Reboot) devlink_reboot_to_menu();
}

// --- Setup and per-frame entry point ----------------------------------------

void devlink_init(void)
{
    // usb.c has already probed the cart and unlocked the register block; this
    // only asks which EverDrive it found. V-series carts answer here too, and
    // they are excluded on purpose: the bootloader-ROM bit below is documented
    // for the X-series, and guessing at it on other hardware is not a thing to
    // do with a register that decides what the console executes next.
    if (usb_getcart() != CART_EVERDRIVE)
    {
        debugf("devlink: no EverDrive64 found, remote reboot unavailable\n");
        return;
    }

    uint32_t id = io_read(EDX_REG_EDID);
    if (id != EDX_ID_X7 && id != EDX_ID_X5)
    {
        debugf("devlink: EverDrive64 id %08lX is not X-series, "
               "remote reboot unavailable\n", (unsigned long)id);
        return;
    }

    devlinkReady = true;
    register_VI_handler(devlink_vi_watchdog);

    debugf("devlink: EverDrive64 %s ready, send \"%s\" to return to the cart menu\n",
           id == EDX_ID_X7 ? "X7" : "X5", DEVLINK_COMMAND);
}

void devlink_poll(void)
{
    if (!devlinkReady) return;

    // Tell the watchdog the loop is alive before doing anything that could
    // block, so a slow frame is never mistaken for a dead one.
    ++devlinkHeartbeat;

    switch (devlink_take_command())
    {
        case DevlinkCmd_Reboot: devlink_reboot_to_menu(); break;
        case DevlinkCmd_Probe:  devlink_probe(); break;
        case DevlinkCmd_None:   break;
    }
}

// --- The reboot -------------------------------------------------------------

// Hands control to the bootloader's IPL3 with the register state the CPU has at
// power-on. Written from the documented boot contract rather than copied:
// krikzz's reference implementation is GPLv3 and this project is MIT.
//
// $sp and $ra are overwritten, so there is no returning from here in any sense
// the compiler would recognise -- which is why the whole path is noreturn and
// why the clobber list does not try to describe what this does.
static void devlink_enter_ipl3(void) __attribute__((noreturn));
static void devlink_enter_ipl3(void)
{
    __asm__ __volatile__(
        ".set push                  \n"
        ".set noreorder             \n"
        "  lui   $t0, 0x8000        \n"  // the boot info block at 0x80000300
        "  move  $s3, $zero         \n"  // osRomType:   0 = cartridge
        "  lw    $s4, 0x0300($t0)   \n"  // osTvType:    whatever booted us
        "  move  $s5, $zero         \n"  // osResetType: 0 = cold
        "  ori   $s6, $zero, %[cic] \n"  // osCicId
        "  lw    $s7, 0x0314($t0)   \n"  // osVersion
        "  lui   $sp, 0xA400        \n"  // the stack IPL3 starts with, in DMEM
        "  ori   $sp, $sp, 0x1FF0   \n"
        "  lui   $ra, 0xA400        \n"
        "  ori   $ra, $ra, 0x1550   \n"
        "  lui   $t3, 0xA400        \n"  // set the target in full before jr:
        "  ori   $t3, $t3, 0x0040   \n"  // the delay slot is too late for it
        "  jr    $t3                \n"
        "  nop                      \n"
        ".set pop                   \n"
        :
        : [cic] "i"(CIC_SEED_6102)
        : "memory");

    __builtin_unreachable();
}

void devlink_reboot_to_menu(void)
{
    // Past this line the console is going to restart whether or not the rest
    // works, so there is nothing to check and nowhere to report a failure to.
    disable_interrupts();

    // Quiet every bus master that could still be running. Deliberately without
    // rspq_wait() or audio_close(): the reason to reboot is usually that
    // something is wedged, and both of those wait on the thing that is wedged.
    // Halting the RSP is what stops new work reaching the RDP.
    *MI_MASK = MI_WMASK_CLR_ALL;
    *SP_STATUS = SP_WSTATUS_SET_HALT;
    while (*SP_DMA_BUSY != 0) { }
    *VI_CTRL = 0;
    *DEVLINK_AI_CONTROL = 0;
    *DEVLINK_AI_STATUS = 0;

    // The PI is the one bus we are about to depend on, so it gets reset rather
    // than merely stopped, and put back on the conservative cartridge timings.
    // libdragon and the cart's own initialisation both speed dom1 up for the
    // SDRAM that is about to stop being there; the bootloader ROM behind it
    // wants the stock values.
    dma_wait();
    *PI_STATUS = DEVLINK_PI_WSTATUS_RESET;
    *DEVLINK_PI_BSD_DOM1_LAT = 0x40;
    *DEVLINK_PI_BSD_DOM1_PWD = 0x12;
    *DEVLINK_PI_BSD_DOM1_PGS = 0x07;
    *DEVLINK_PI_BSD_DOM1_RLS = 0x03;

    // Swap the cart's bootloader ROM in for our own. From here the cartridge
    // window is no longer this game -- every read below comes from the cart's
    // boot ROM, which is the point.
    io_write(EDX_REG_KEY, EDX_KEY_UNLOCK);
    io_write(EDX_REG_SYS_CFG, EDX_SYS_CFG_BROM);

    // Fill the legacy boot information block.
    //
    // This is the bug that hung the console the first time this ran. libdragon
    // replaces the console's IPL3 with its own, and that one only writes the
    // block at 0x80000300 when it is built in COMPAT mode -- otherwise it keeps
    // the same information in DMEM and leaves 0x80000300 holding whatever was
    // in RDRAM. The handoff below reads osTvType straight out of that block, so
    // it was handing the cart's bootloader a garbage TV type: no video signal,
    // no menu, and a power cycle to get back.
    //
    // Written uncached so that no cache state has to be right for it to land,
    // and written in full rather than just the field we read, because the
    // bootloader is an ordinary N64 ROM and may read any of it.
    volatile uint32_t *bootInfo = (volatile uint32_t *)0xA0000300;
    bootInfo[0] = (uint32_t)get_tv_type();   // osTvType
    bootInfo[1] = 0;                          // osRomType: cartridge
    bootInfo[2] = 0xB0000000;                 // osRomBase
    bootInfo[3] = 0;                          // osResetType: cold
    bootInfo[4] = CIC_SEED_6102;              // osCicId
    bootInfo[5] = 0;                          // osVersion
    bootInfo[6] = (uint32_t)get_memory_size(); // osMemSize
    bootInfo[7] = 0;                          // osAppNmiBuffer

    // Copy the bootloader's IPL3 into RSP DMEM, one word at a time straight
    // from the cartridge. Not DMA: the PI was just reset, this is a kilobyte,
    // and a loop that cannot fail halfway is worth more here than speed.
    for (unsigned i = 0; i < IPL3_WORDS; ++i)
    {
        DMEM_IPL3[i] = BROM_IPL3[i];
    }

    // IPL3 is about to write over RDRAM with code of its own, and the caches
    // still describe a ROM that is no longer in the cartridge window.
    data_cache_writeback_invalidate_all();
    inst_cache_invalidate_all();

    devlink_enter_ipl3();
}

#else // NODEAL_DEVLINK

// Built with DEVLINK=0. The point of the flag is that the ROM then contains no
// code that hands the console to anything else, so the implementations above
// are not compiled rather than merely switched off.

bool devlink_available(void)
{
    return false;
}

void devlink_init(void)
{
}

void devlink_poll(void)
{
}

void devlink_reboot_to_menu(void)
{
    // Declared noreturn and unreachable -- devlink_available() is false, so
    // nothing in the ROM calls this. Spinning is the only honest thing left.
    while (1) { }
}

#endif // NODEAL_DEVLINK
