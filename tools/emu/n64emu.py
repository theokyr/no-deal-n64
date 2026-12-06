#!/usr/bin/env python3
"""Run an N64 ROM in ares on a private X server: capture frames, script input.

Everything happens on an Xvfb display created for the run and torn down with it,
so nothing touches the desktop session -- no window takes focus, no audio device
is opened, and the user's own ares configuration is never read or written (ares
is handed a throwaway settings file inside the run directory).

    tools/emu/n64emu.py                       # boot the ROM, capture frames
    tools/emu/n64emu.py --keys "start, wait 500, down x3, a, shot"
    tools/emu/n64emu.py --doctor              # check the host has what we need

Every run writes <out>/result.json describing what happened, so an agent can act
on the outcome without reading the emulator log. See tools/emu/README.md.

Verified against ares v148.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import select
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]

# --- ares input bindings ----------------------------------------------------
# ares stores each mapped input as up to three ";"-separated assignments, each
# "0x{deviceID:x}/{groupID}/{inputID}".  Its X11 keyboard driver never calls
# setID() or setIdentifier(), so the device id is 0, and a HID::Keyboard has a
# single group (GroupID::Button == 0).  inputID is the key's index in the table
# InputKeyboardXlib::initialize() builds -- so the numbers below are positions
# in that table, counting keys.push_back() calls from zero
# (ruby/input/keyboard/xlib.cpp).  To add a key, count its position there.
#
# ares reads the keyboard with XQueryKeymap on the root window rather than X
# events, which is why synthetic XTEST input reaches it with no focus and no
# window manager -- and why it must be held for at least one emulated frame.
# The deviceID is an HID::Device id, packed pathID<<32 | vendorID<<16 |
# productID (nall/hid.hpp). ares' X11 keyboard driver sets pathID 0 and the
# generic keyboard vendor/product 0x0000/0x0001, so the keyboard's id is 1, not
# 0. A binding written with 0x0 parses, survives a round trip through the
# settings file, and silently never matches a device -- indistinguishable from
# input not working at all.
KEYBOARD_DEVICE_ID = 1

KEYS: dict[str, tuple[int, str]] = {
    # ares name      inputID  xdotool keysym
    "Escape":       (0,  "Escape"),
    "Q":            (51, "q"),
    "W":            (57, "w"),
    "I":            (43, "i"),
    "J":            (44, "j"),
    "K":            (45, "k"),
    "L":            (46, "l"),
    "X":            (58, "x"),
    "Z":            (60, "z"),
    "Keypad2":      (71, "KP_2"),
    "Keypad4":      (73, "KP_4"),
    "Keypad6":      (75, "KP_6"),
    "Keypad8":      (77, "KP_8"),
    "Up":           (84, "Up"),
    "Down":         (85, "Down"),
    "Left":         (86, "Left"),
    "Right":        (87, "Right"),
    "Return":       (89, "Return"),
    "Spacebar":     (90, "space"),
}

# Script alias -> (ares gamepad input name, key from KEYS).
BUTTONS: dict[str, tuple[str, str]] = {
    "a":      ("A",       "X"),
    "b":      ("B",       "Z"),
    "start":  ("Start",   "Return"),
    "z":      ("Z",       "Spacebar"),
    "l":      ("L",       "Q"),
    "r":      ("R",       "W"),
    "up":     ("Up",      "Up"),
    "down":   ("Down",    "Down"),
    "left":   ("Left",    "Left"),
    "right":  ("Right",   "Right"),
    "cup":    ("C-Up",    "I"),
    "cdown":  ("C-Down",  "K"),
    "cleft":  ("C-Left",  "J"),
    "cright": ("C-Right", "L"),
    "sup":    ("L-Up",    "Keypad8"),
    "sdown":  ("L-Down",  "Keypad2"),
    "sleft":  ("L-Left",  "Keypad4"),
    "sright": ("L-Right", "Keypad6"),
}

PAD = "Nintendo64/Input/Controller.Port.1/Gamepad"

# Above this neighbour-difference score a frame is almost certainly an
# uninitialised framebuffer rather than anything the ROM drew. See capture().
NOISE_THRESHOLD = 0.03

# Toolchain prefixes to search when N64_INST is not exported, same order as the
# Makefile uses.
N64_INST_SEARCH = [
    "$HOME/.local/n64_inst",
    "$HOME/n64_inst",
    "/opt/libdragon",
    "/opt/n64_inst",
    "/usr/local/n64_inst",
    "/n64_toolchain",
]

ANSI = re.compile(r"\x1b\[[0-9;]*m")
# ares' own stdout, everything else on the stream came from the ROM: ares
# implements the N64's ISViewer debug port, so libdragon's debugf() output
# (including its assertion and RSP crash dumps) arrives here for free. The ROM
# only has to call debug_init_isviewer().
RE_ARES_OWN = re.compile(
    r"^(\[WARN\]|\[unusual\]|\[PI::|\[Bus::|\[SI::|\[AI::|\[VI::|\[RDP|\[RSP"
    r"|OpenGL |Vulkan |RSP vectorization|Loaded |ares: |GDB |  )")
RE_FREEZE = re.compile(r"\[Bus::freezeUnmapped\].*")
RE_FREEZE_PARTS = re.compile(r"area:\s*(0x[0-9a-fA-F]+)\s*\(PC:\s*([0-9a-fA-F]+)\)")
RE_ASSERT = re.compile(r"(?:^|\s)(\S+:\d+):.*Assertion `([^']*)' failed")
RE_UNUSUAL = re.compile(r"\[unusual\]\s*(.*)")


def to_bml(flat: dict[str, str]) -> str:
    """Serialise {"a/b": "v"} as the indented BML tree ares reads."""
    tree: dict = {}
    for path, value in flat.items():
        node = tree
        parts = path.split("/")
        for part in parts[:-1]:
            node = node.setdefault(part, {})
        node[parts[-1]] = value

    lines: list[str] = []

    def emit(node: dict, depth: int) -> None:
        for key, value in node.items():
            pad = "  " * depth
            if isinstance(value, dict):
                lines.append(f"{pad}{key}")
                emit(value, depth + 1)
            else:
                lines.append(f"{pad}{key}: {value}")

    emit(tree, 0)
    return "\n".join(lines) + "\n"


def die(message: str, code: int = 3) -> None:
    print(f"n64emu: {message}", file=sys.stderr)
    raise SystemExit(code)


def run(cmd: list[str], **kwargs) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, capture_output=True, text=True, **kwargs)


def n64_bin(tool: str) -> str | None:
    """Locate a toolchain binary (for symbolising addresses)."""
    inst = os.environ.get("N64_INST")
    roots = [inst] if inst else []
    roots += [os.path.expandvars(p) for p in N64_INST_SEARCH]
    for root in roots:
        if not root:
            continue
        candidate = Path(root) / "bin" / tool
        if candidate.is_file():
            return str(candidate)
    return shutil.which(tool)


# --- private X server -------------------------------------------------------
class Xvfb:
    """An X server that exists only for this run.

    -displayfd lets the server pick a free display and tell us which, instead of
    guessing :99 and colliding with another run.
    """

    def __init__(self, width: int, height: int, log: Path):
        self.width, self.height, self.log = width, height, log
        self.display: str | None = None
        self.proc: subprocess.Popen | None = None

    def start(self, timeout: float = 10.0) -> str:
        read_fd, write_fd = os.pipe()
        handle = self.log.open("wb")
        try:
            self.proc = subprocess.Popen(
                ["Xvfb", "-displayfd", str(write_fd), "-screen", "0",
                 f"{self.width}x{self.height}x24", "-ac", "-nolisten", "tcp"],
                pass_fds=(write_fd,), stdout=handle, stderr=handle,
                start_new_session=True,
            )
        finally:
            os.close(write_fd)
            handle.close()

        deadline = time.monotonic() + timeout
        digits = b""
        while time.monotonic() < deadline:
            if self.proc.poll() is not None:
                os.close(read_fd)
                die(f"Xvfb exited immediately ({self.proc.returncode}); see {self.log}")
            ready, _, _ = select.select([read_fd], [], [], 0.2)
            if ready:
                chunk = os.read(read_fd, 32)
                digits += chunk
                if b"\n" in digits:
                    break
        os.close(read_fd)
        number = digits.decode(errors="replace").strip()
        if not number.isdigit():
            die(f"Xvfb never reported a display number; see {self.log}")
        self.display = f":{number}"
        return self.display

    def stop(self) -> None:
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.proc.kill()


# --- the emulator ------------------------------------------------------------
class Ares:
    def __init__(self, rom: Path, run_dir: Path, display: str, args):
        self.rom, self.run_dir, self.display, self.args = rom, run_dir, display, args
        self.proc: subprocess.Popen | None = None
        self.window: str | None = None
        self.presses: list[subprocess.Popen] = []
        self.log = run_dir / "ares.log"
        self.audio = bool(getattr(args, "audio", False))

    def settings(self, engine: str) -> dict[str, str]:
        home = self.run_dir / "home"
        if self.audio:
            # ares follows HOME, which this harness already redirects, so a
            # null default device here cannot escape into the real mixer.
            home.mkdir(parents=True, exist_ok=True)
            (home / ".asoundrc").write_text(
                "pcm.!default { type null }\nctl.!default { type null }\n")
        shots = self.run_dir / "ares-screenshots"
        for path in (home, shots):
            path.mkdir(parents=True, exist_ok=True)
        settings = {
            # ares fills a *missing* key with a zero/empty default rather than
            # its normal one, and an empty Input/Driver means no input devices
            # exist at all -- so every key that matters is named here, not left
            # out.
            #
            # Audio is off by default because this runs beside somebody's work.
            # But "off" is not the same as "silent": with no driver nothing
            # drains the AI, so the ROM's mixer finds no free buffer, does no
            # work, and a frame-time measurement taken that way understates what
            # audio really costs. --audio opens a real ALSA device pointed at a
            # null sink, which drains at the correct rate and still makes no
            # sound. Measure with it; leave it off for screenshots.
            "Audio/Driver": "ALSA" if self.audio else "None",
            "Audio/Frequency": "48000",
            "Audio/Latency": "20",
            # Blocking means ares paces emulation to the audio device draining,
            # which is how a desktop ares is normally configured and is the only
            # way this harness can see a pacing problem at all. With it off, a
            # ROM whose audio starves still reports a clean sixty.
            "Audio/Blocking": "true" if self.audio else "false",
            "Input/Driver": "SDL",
            # With no window manager the window never gains focus, and ares
            # pauses a defocused emulator by default.
            "Input/Defocus": "Allow",
            "Video/Driver": "OpenGL 3.2",
            "Video/Format": "ARGB24",
            "Video/Output": "Scale",
            "Video/FixedScale": "1",
            "Video/AspectCorrectionMode": "Standard",
            "Video/AdaptiveSizing": "true",
            "Boot/Prefer": "NTSC-U",
            "Nintendo64/ExpansionPak": "true",
            "Video/WindowWidth": str(self.args.width),
            "Video/WindowHeight": str(self.args.height),
            "Video/Shader": "None",
            # Keep captures close to what the game actually drew.
            "Video/ColorEmulation": "false",
            "Video/InterframeBlending": "false",
            "Video/Overscan": "false",
            "Video/Quality": "SD",
            "Video/Supersampling": "false",
            "General/ShowStatusBar": "false",
            "General/AutoSaveMemory": "false",
            "General/HomebrewMode": "true",
            "General/ForceInterpreter": "true" if engine == "interpreter" else "false",
            # Trailing separator matters: ares concatenates without adding one.
            "Paths/Home": f"{home}{os.sep}",
            "Paths/Saves": f"{home}{os.sep}",
            "Paths/Screenshots": f"{shots}{os.sep}",
        }
        for alias, (pad_input, key) in BUTTONS.items():
            settings[f"{PAD}/{pad_input}"] = \
                f"0x{KEYBOARD_DEVICE_ID:x}/0/{KEYS[key][0]};;"
        if self.args.gdb:
            settings["DebugServer/Enabled"] = "true"
            settings["DebugServer/Port"] = str(self.args.gdb_port)
            # Bind loopback only; IPv4 mode in ares listens on every interface.
            settings["DebugServer/UseIPv4"] = "false"
            if self.args.gdb_wait:
                settings["Boot/AwaitGDBClient"] = "true"
        return settings

    def start(self, engine: str) -> None:
        # Everything goes through the settings file rather than --setting,
        # because ares silently ignores --setting for input bindings: the pad
        # mappings are built from the file at startup, and an override supplied
        # that way never reaches them -- ares writes ";;" straight back out.
        settings_file = self.run_dir / "settings.bml"
        settings_file.write_text(to_bml(self.settings(engine)), encoding="utf-8")

        cmd = [
            self.args.ares,
            "--settings-file", str(settings_file),
            "--system", "Nintendo 64",
            "--kiosk",              # no menu bar in the captures; implies no file prompt
            str(self.rom),
        ]
        (self.run_dir / "ares-command.txt").write_text(
            "\n".join(cmd) + "\n", encoding="utf-8")

        env = dict(os.environ, DISPLAY=self.display)
        env.pop("WAYLAND_DISPLAY", None)   # GTK must use our X server, not the session
        handle = self.log.open("wb")
        # Own process group so the whole emulator can be signalled as a unit.
        self.proc = subprocess.Popen(
            cmd, stdout=handle, stderr=subprocess.STDOUT, env=env,
            start_new_session=True,
        )
        handle.close()

    @property
    def alive(self) -> bool:
        return self.proc is not None and self.proc.poll() is None

    def find_window(self, timeout: float = 20.0) -> str | None:
        """The emulator's output window, by geometry: with no window manager
        there are also tiny utility windows on the display."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline and self.alive:
            found = run(["xdotool", "search", "--name", "."],
                        env=dict(os.environ, DISPLAY=self.display))
            best, best_area = None, 0
            for wid in found.stdout.split():
                geometry = run(["xdotool", "getwindowgeometry", "--shell", wid],
                               env=dict(os.environ, DISPLAY=self.display))
                values = dict(
                    line.split("=", 1) for line in geometry.stdout.splitlines()
                    if "=" in line
                )
                try:
                    area = int(values.get("WIDTH", 0)) * int(values.get("HEIGHT", 0))
                except ValueError:
                    continue
                if int(values.get("WIDTH", 0)) >= 320 and area > best_area:
                    best, best_area = wid, area
            if best:
                self.window = best
                return best
            time.sleep(0.25)
        return None

    def press(self, alias: str, hold_ms: int) -> None:
        """Hold a button for hold_ms without blocking the timeline.

        The whole press must happen inside ONE xdotool process. The X server
        releases keys injected with XTEST when the injecting client disconnects,
        so `xdotool keydown k` in its own process presses and instantly releases
        the key and the emulator never sees it -- verified with XQueryKeymap,
        which is how ares reads the keyboard. One keydown/sleep/keyup
        invocation holds it; running it in the background lets frames be
        captured while the button is down.
        """
        keysym = KEYS[BUTTONS[alias][1]][1]
        self.presses.append(subprocess.Popen(
            ["xdotool", "keydown", keysym, "sleep", f"{hold_ms / 1000:.3f}",
             "keyup", keysym],
            env=dict(os.environ, DISPLAY=self.display),
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))

    def finish_presses(self) -> None:
        for press in self.presses:
            try:
                press.wait(timeout=5)
            except subprocess.TimeoutExpired:
                press.kill()
        self.presses.clear()

    def capture(self, path: Path) -> dict | None:
        if not self.window:
            return None
        env = dict(os.environ, DISPLAY=self.display)
        shot = run(["import", "-window", self.window, "-silent", str(path)], env=env)
        if shot.returncode != 0 or not path.exists():
            # A dying emulator can unmap its window mid-capture.
            shot = run(["import", "-window", "root", "-silent", str(path)], env=env)
            if shot.returncode != 0 or not path.exists():
                return None
        probe = run(["magick", "identify", "-format",
                     "%w %h %k %[fx:int(mean*255)]", str(path)])
        try:
            width, height, colors, mean = probe.stdout.split()
            info = {"width": int(width), "height": int(height),
                    "colors": int(colors), "mean": int(mean)}
        except ValueError:
            info = {}
        # One unique colour means the game drew nothing we can see.
        info["blank"] = info.get("colors", 1) <= 1
        # A colour count alone cannot tell a drawn frame from an N64 showing a
        # framebuffer nobody wrote: uninitialised RDRAM has *thousands* of
        # colours. What separates them is that the noise changes on almost every
        # pixel, so measure the mean difference between neighbouring pixels.
        # Measured: unwritten framebuffer ~0.07, real 2D or 3D frames 0.003-0.008.
        noise = run(["magick", str(path), "(", "+clone", "-roll", "+1+0", ")",
                     "-compose", "difference", "-composite", "-colorspace", "gray",
                     "-format", "%[fx:mean]", "info:"])
        try:
            info["noise"] = round(float(noise.stdout.strip()), 4)
            info["looks_unrendered"] = info["noise"] > NOISE_THRESHOLD
        except ValueError:
            pass
        info["file"] = path.name
        return info

    def stop(self) -> int | None:
        """Signal the process group, not just the leader: the emulator spawns
        render and audio threads, and ares' Vulkan backend holds GPU resources
        we want released on the way out."""
        if not self.proc:
            return None
        if self.proc.poll() is None:
            try:
                os.killpg(os.getpgid(self.proc.pid), signal.SIGTERM)
            except (ProcessLookupError, PermissionError):
                pass
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(os.getpgid(self.proc.pid), signal.SIGKILL)
                except (ProcessLookupError, PermissionError):
                    pass
                try:
                    self.proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    pass
        return self.proc.returncode


# --- input / capture timeline ------------------------------------------------
def parse_script(script: str, start: float, hold_ms: int, gap_ms: int) -> list[tuple]:
    """Turn "start, wait 500, down x3, a, shot" into absolute-time events.

    Waits are milliseconds. The script's own timing decides when each event
    lands, so the whole run is one sorted timeline rather than nested sleeps.

    Note that a tap or a hold has finished -- key released -- before the next
    event runs, so a "shot" after one shows the state *after* the press, never
    the button held down. To capture a frame mid-press, drive it by hand:
    "keydown a, wait 200, shot, keyup a".
    """
    events: list[tuple] = []
    clock = start
    # keydown/keyup are paired into one held press, because a press has to live
    # inside a single xdotool process to survive at all -- see Ares.press().
    pending: dict[str, float] = {}
    for raw in re.split(r"[,;]", script):
        token = raw.strip()
        if not token:
            continue
        parts = token.split()
        head = parts[0].lower()
        if head == "wait":
            if len(parts) != 2 or not parts[1].isdigit():
                die(f"input script: 'wait' needs milliseconds, got {token!r}")
            clock += int(parts[1]) / 1000
        elif head == "shot":
            label = parts[1] if len(parts) > 1 else None
            events.append((clock, "shot", label))
        elif head in ("keydown", "keyup"):
            if len(parts) != 2 or parts[1].lower() not in BUTTONS:
                die(f"input script: '{head} <button>' expected, got {token!r}")
            alias = parts[1].lower()
            if head == "keydown":
                if alias in pending:
                    die(f"input script: {alias!r} is already held down")
                pending[alias] = clock
            else:
                if alias not in pending:
                    die(f"input script: 'keyup {alias}' with no matching keydown")
                held_for = clock - pending.pop(alias)
                if held_for < 0.05:
                    die(f"input script: {alias!r} would be held for "
                        f"{held_for * 1000:.0f}ms; add a 'wait' so the emulator "
                        "sees at least one frame with it down")
                events.append((clock - held_for, "press",
                               (alias, int(round(held_for * 1000)))))
        elif head == "hold":
            if len(parts) != 3 or parts[1].lower() not in BUTTONS or not parts[2].isdigit():
                die(f"input script: 'hold <button> <ms>' expected, got {token!r}")
            events.append((clock, "press", (parts[1].lower(), int(parts[2]))))
            clock += int(parts[2]) / 1000 + gap_ms / 1000
        elif head in BUTTONS:
            repeat = 1
            if len(parts) == 2 and re.fullmatch(r"x\d+", parts[1].lower()):
                repeat = int(parts[1][1:])
            elif len(parts) != 1:
                die(f"input script: unexpected {token!r}")
            for _ in range(repeat):
                events.append((clock, "press", (head, hold_ms)))
                clock += hold_ms / 1000 + gap_ms / 1000
        else:
            die(f"input script: unknown button {head!r}; "
                f"known: {', '.join(sorted(BUTTONS))}")

    # Anything still held at the end of the script is released with it.
    for alias, down_at in pending.items():
        held_for = max(clock - down_at, 0.1)
        events.append((down_at, "press", (alias, int(round(held_for * 1000)))))
    return events


# --- log analysis -----------------------------------------------------------
def analyse_log(log: Path, elf: Path | None) -> dict:
    text = ANSI.sub("", log.read_text(errors="replace")) if log.exists() else ""
    result: dict = {"freeze": None, "assertion": None, "unusual": [],
                    "rom_output": []}

    # Anything ares did not print itself came from the ROM over ISViewer.
    rom_lines = [line for line in text.splitlines()
                 if line.strip() and not RE_ARES_OWN.match(line)]
    if rom_lines:
        (log.parent / "rom.log").write_text("\n".join(rom_lines) + "\n",
                                            encoding="utf-8")
        result["rom_output"] = rom_lines[-40:]

    for line in text.splitlines():
        found = RE_UNUSUAL.search(line)
        if found:
            note = found.group(1).strip()
            if note not in result["unusual"]:
                result["unusual"].append(note)

    freeze = RE_FREEZE.search(text)
    if freeze:
        detail: dict = {"message": freeze.group(0).strip()}
        parts = RE_FREEZE_PARTS.search(freeze.group(0))
        if parts:
            detail["address"] = parts.group(1)
            detail["pc"] = f"0x{parts.group(2)}"
            detail.update(symbolise(parts.group(2), elf))
        result["freeze"] = detail

    assertion = RE_ASSERT.search(text)
    if assertion:
        result["assertion"] = {"where": assertion.group(1),
                               "expression": assertion.group(2)}
    return result


def symbolise(address: str, elf: Path | None) -> dict:
    """Map a guest PC back to a function and source line, when we have the ELF
    the ROM was built from."""
    if not elf or not elf.is_file():
        return {}
    addr2line = n64_bin("mips64-elf-addr2line")
    if not addr2line:
        return {}
    out = run([addr2line, "-f", "-e", str(elf), f"0x{address.lstrip('0x')}"])
    lines = [line.strip() for line in out.stdout.splitlines() if line.strip()]
    if len(lines) >= 2:
        return {"symbol": lines[0], "source": lines[1]}
    return {}


# --- doctor -----------------------------------------------------------------
def doctor(args) -> int:
    ok = True
    print("n64emu doctor")
    for tool, why in [("Xvfb", "private X server"),
                      ("xdotool", "synthetic input"),
                      ("import", "frame capture (imagemagick)"),
                      ("magick", "frame inspection (imagemagick)")]:
        path = shutil.which(tool)
        print(f"  {'ok ' if path else 'MISS'} {tool:<9} {path or 'not found'}  -- {why}")
        ok &= bool(path)

    ares = shutil.which(args.ares) or (args.ares if Path(args.ares).is_file() else None)
    version = run([ares, "--version"]).stdout.strip() if ares else ""
    print(f"  {'ok ' if ares else 'MISS'} {'ares':<9} {ares or 'not found'} {version}")
    ok &= bool(ares)

    icds = sorted(Path("/usr/share/vulkan/icd.d").glob("*.json")) \
        if Path("/usr/share/vulkan/icd.d").is_dir() else []
    print(f"  {'ok ' if icds else 'WARN'} {'vulkan':<9} "
          f"{', '.join(p.name for p in icds) or 'no ICD found'}"
          "  -- ares renders the RDP with Vulkan")

    addr2line = n64_bin("mips64-elf-addr2line")
    print(f"  {'ok ' if addr2line else 'WARN'} {'addr2line':<9} "
          f"{addr2line or 'not found'}  -- optional, symbolises crash addresses")

    rom = Path(args.rom) if args.rom else REPO / "no-deal.z64"
    print(f"  {'ok ' if rom.is_file() else 'WARN'} {'rom':<9} {rom}"
          f"{'' if rom.is_file() else '  -- run make first'}")
    return 0 if ok else 3


# --- main -------------------------------------------------------------------
def main() -> int:
    parser = argparse.ArgumentParser(
        description="Run an N64 ROM in ares on a private X server.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="buttons: " + ", ".join(sorted(BUTTONS)),
    )
    parser.add_argument("rom", nargs="?", help="ROM to run (default: no-deal.z64)")
    parser.add_argument("--elf", help="ELF with symbols (default: no-deal.elf)")
    parser.add_argument("--seconds", type=float, default=None,
                        help="how long to run; default is just past the last event")
    parser.add_argument("--shot-at", default=None,
                        help="comma-separated seconds to capture, e.g. 1,4,8")
    parser.add_argument("--keys", default=None,
                        help='input script, e.g. "start, wait 500, down x3, a, shot"')
    parser.add_argument("--keys-at", type=float, default=4.0,
                        help="seconds to wait before the input script starts (default 4)")
    parser.add_argument("--hold-ms", type=int, default=120,
                        help="how long a tap holds a key (default 120ms, ~7 frames)")
    parser.add_argument("--gap-ms", type=int, default=100,
                        help="pause after each tap (default 100ms)")
    parser.add_argument("--engine", choices=["auto", "recompiler", "interpreter"],
                        default="auto",
                        help="auto retries with the interpreter if the "
                             "recompiler asserts (default)")
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=480)
    parser.add_argument("--out", default=None, help="run directory")
    parser.add_argument("--ares", default=os.environ.get("ARES", "ares"))
    parser.add_argument("--gdb", action="store_true",
                        help="enable ares' GDB server")
    parser.add_argument("--gdb-port", type=int, default=9123)
    parser.add_argument("--gdb-wait", action="store_true",
                        help="halt at boot until a debugger attaches")
    parser.add_argument("--doctor", action="store_true",
                        help="check the host can do all this, then exit")
    parser.add_argument("--json", action="store_true",
                        help="print result.json to stdout")
    parser.add_argument("--audio", action="store_true",
                        help="open a real (but null-sinked) audio device, so the "
                             "AI actually drains and frame timings include the "
                             "true cost of the mixer")
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()

    if args.doctor:
        return doctor(args)

    rom = Path(args.rom) if args.rom else REPO / "no-deal.z64"
    if not rom.is_file():
        die(f"no ROM at {rom} (run make first)")
    elf = Path(args.elf) if args.elf else rom.with_suffix(".elf")

    for tool in ("Xvfb", "xdotool", "import", "magick"):
        if not shutil.which(tool):
            die(f"{tool} not found; run --doctor")

    # Build the timeline before starting anything, so a bad script fails fast.
    events: list[tuple] = []
    if args.keys:
        events += parse_script(args.keys, args.keys_at, args.hold_ms, args.gap_ms)
    if args.shot_at:
        for piece in args.shot_at.split(","):
            piece = piece.strip()
            if piece:
                try:
                    events.append((float(piece), "shot", None))
                except ValueError:
                    die(f"--shot-at wants seconds, got {piece!r}")
    if not events:
        span = args.seconds if args.seconds else 8.0
        events = [(span / 2, "shot", None), (span, "shot", None)]
    last_event = max(time_ for time_, *_ in events)
    end = args.seconds if args.seconds else last_event + 1.0
    end = max(end, last_event)
    events.sort(key=lambda event: event[0])

    stamp = time.strftime("%Y%m%d-%H%M%S", time.gmtime())
    run_dir = Path(args.out) if args.out else \
        Path(__file__).resolve().parent / "runs" / f"{stamp}-{rom.stem}"
    run_dir.mkdir(parents=True, exist_ok=True)

    attempts = ["recompiler", "interpreter"] if args.engine == "auto" else [args.engine]
    result: dict = {}
    for index, engine in enumerate(attempts):
        result = play(rom, elf, run_dir, engine, events, end, args)
        retry = (result["status"] == "assertion" and index + 1 < len(attempts))
        if not retry:
            break
        # The recompiler asserted; keep its log and try again interpreted.
        (run_dir / "ares.log").replace(run_dir / "ares-recompiler.log")
        result["fallback_from"] = engine
        if not args.quiet:
            print("n64emu: ares' recompiler asserted; retrying with "
                  "--engine interpreter", file=sys.stderr)

    (run_dir / "result.json").write_text(
        json.dumps(result, indent=2) + "\n", encoding="utf-8")

    if args.json:
        print(json.dumps(result, indent=2))
    elif not args.quiet:
        report(result, run_dir)

    if result["status"] in ("frozen", "assertion", "no-window", "died"):
        return 2
    # A ROM that runs but never draws is a failure too, and the only signal an
    # agent has for it.
    if result["shots"] and result["unrendered_shots"] == len(result["shots"]):
        return 2
    return 0


def play(rom: Path, elf: Path, run_dir: Path, engine: str,
         events: list[tuple], end: float, args) -> dict:
    xvfb = Xvfb(args.width + 64, args.height + 64, run_dir / "xvfb.log")
    display = xvfb.start()
    emulator = Ares(rom, run_dir, display, args)
    shots: list[dict] = []
    status = "ok"
    try:
        emulator.start(engine)
        if not emulator.find_window():
            status = "died" if not emulator.alive else "no-window"
        else:
            started = time.monotonic()
            for when, kind, payload in events:
                remaining = when - (time.monotonic() - started)
                if remaining > 0:
                    time.sleep(remaining)
                if not emulator.alive:
                    status = "died"
                    break
                now = time.monotonic() - started
                if kind == "shot":
                    label = payload or f"{now:05.2f}s"
                    info = emulator.capture(run_dir / f"shot-{label}.png")
                    if info:
                        info["at"] = round(now, 2)
                        shots.append(info)
                elif kind == "press":
                    alias, hold = payload
                    emulator.press(alias, hold)

            else:
                remaining = end - (time.monotonic() - started)
                if remaining > 0:
                    time.sleep(remaining)
                if emulator.alive:
                    info = emulator.capture(run_dir / "shot-final.png")
                    if info:
                        info["at"] = round(time.monotonic() - started, 2)
                        shots.append(info)
                else:
                    status = "died"
        emulator.finish_presses()
        exit_code = emulator.stop()
    finally:
        emulator.stop()
        xvfb.stop()

    findings = analyse_log(emulator.log, elf)
    if findings["assertion"]:
        status = "assertion"
    elif findings["freeze"]:
        status = "frozen"

    return {
        "rom": str(rom),
        "engine": engine,
        "status": status,
        "ares_exit_code": exit_code,
        "display": display,
        "seconds": round(end, 2),
        "shots": shots,
        "blank_shots": sum(1 for shot in shots if shot.get("blank")),
        "unrendered_shots": sum(1 for shot in shots
                                if shot.get("looks_unrendered")),
        **findings,
        "run_dir": str(run_dir),
        "log": str(emulator.log),
    }


def report(result: dict, run_dir: Path) -> None:
    print(f"n64emu: {result['status']}  engine={result['engine']}"
          f"  shots={len(result['shots'])}"
          f" ({result['blank_shots']} blank,"
          f" {result['unrendered_shots']} unrendered)")
    if result["shots"] and result["unrendered_shots"] == len(result["shots"]):
        print("  every captured frame looks like a framebuffer nobody wrote: "
              "the ROM is not drawing")
    freeze = result.get("freeze")
    if freeze:
        where = freeze.get("symbol", "?")
        source = freeze.get("source", "")
        print(f"  froze on {freeze.get('address', '?')} "
              f"at PC {freeze.get('pc', '?')} -> {where} {source}")
    assertion = result.get("assertion")
    if assertion:
        print(f"  ares asserted: {assertion['expression']} "
              f"({assertion['where']})")
    for note in result.get("unusual", [])[:5]:
        print(f"  [unusual] {note}")
    for line in result.get("rom_output", [])[-12:]:
        print(f"  rom| {line}")
    for shot in result["shots"]:
        print(f"  {shot['at']:>6.2f}s  {shot['file']:<22} "
              f"{shot.get('width', '?')}x{shot.get('height', '?')} "
              f"colors={shot.get('colors', '?')} "
              f"noise={shot.get('noise', '?')}"
              f"{'  BLANK' if shot.get('blank') else ''}"
              f"{'  UNRENDERED' if shot.get('looks_unrendered') else ''}")
    print(f"  {run_dir}")


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        raise SystemExit(130)
