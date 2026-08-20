#!/usr/bin/env python3
"""Upload a build to an EverDrive64 X7 without touching the console.

Uploading to an EverDrive requires the cart to be sitting at its own menu, which
normally means a hand on the console for every build. The ROM answers that
itself: src/devlink.c listens on the same USB cable that carries debugf(), and a
"reboot" command puts the console back at the cart menu. This drives the whole
cycle around that.

    tools/deploy.py                     # reboot to the menu, upload, done
    tools/deploy.py --log-seconds 20    # ...then stream the ROM's own output
    tools/deploy.py --reboot-only       # just get back to the menu
    tools/deploy.py --probe             # is there anything for the reboot to boot?
    tools/deploy.py --doctor            # check the host has what we need

If nothing is listening -- the console is off, or the running ROM was built with
DEVLINK=0, or it is wedged past the point where even its VI interrupt runs --
the reboot step reports that and the upload is attempted anyway, because the
cart may well already be at its menu.

Verified end to end against an EverDrive64 X7 on a PAL console.
"""

from __future__ import annotations

import argparse
import os
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]

DEFAULT_ROM = "no-deal.z64"

# What src/devlink.c is listening for. UNFLoader's bare mode forwards each line
# of its stdin to the ROM as a text packet, so the protocol is the word itself.
REBOOT_COMMAND = "reboot"

# How long the cart's own OS takes to boot and mount the SD card before it will
# answer an upload. Generous on purpose: the cost of guessing low is a failed
# upload that looks like a hardware fault.
DEFAULT_MENU_WAIT = 5.0

# UNFLoader's bare-mode input thread sleeps 500ms before its first read, and the
# cart autodetection happens around the same time. Anything typed before that is
# read by nobody.
STARTUP_GRACE = 3.0

# Between typed lines, so each is read as its own command.
COMMAND_GRACE = 1.5


def unfloader_argv(args: list[str]) -> list[str]:
    """Wrap an UNFLoader invocation in a pty.

    UNFLoader prints nothing at all when its output is a plain pipe, and its
    `-d <file>` writes an empty file -- which looks exactly like a ROM that
    never transmitted. `script -qec` gives it the pty it wants while still
    letting us capture what it said.
    """
    inner = " ".join(args)
    return ["script", "-qec", inner, "/dev/null"]


def run_unfloader(args: list[str], stdin: str | None, timeout: float | None) -> tuple[int, str]:
    """Run UNFLoader under a pty, and be able to stop it.

    Its debug mode never exits on its own, so a timeout is the normal way out of
    an attached session rather than an error. Killing the process group rather
    than the process matters here: the thing subprocess knows about is script(1),
    and killing only that would leave UNFLoader attached to the cart -- which the
    next invocation would then fail to open.
    """
    proc = subprocess.Popen(
        unfloader_argv(args),
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        cwd=REPO,
        start_new_session=True,
    )

    try:
        out, _ = proc.communicate(input=stdin, timeout=timeout)
        return proc.returncode, out or ""
    except subprocess.TimeoutExpired:
        try:
            os.killpg(proc.pid, signal.SIGTERM)
        except (ProcessLookupError, PermissionError):
            proc.kill()
        out, _ = proc.communicate()
        raise UnfloaderTimeout(out or "")


def drive_unfloader(args: list[str], lines: list[str], timeout: float) -> tuple[int, str]:
    """Run UNFLoader and type lines at it, with pauses, as a person would.

    See send_reboot() for why the pauses are not optional.
    """
    proc = subprocess.Popen(
        unfloader_argv(args),
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        cwd=REPO,
        start_new_session=True,
    )

    try:
        time.sleep(STARTUP_GRACE)
        for line in lines:
            try:
                proc.stdin.write(line + "\n")
                proc.stdin.flush()
            except (BrokenPipeError, ValueError):
                # The session is gone -- which, after the reboot command, is
                # the expected outcome rather than a failure.
                break
            time.sleep(COMMAND_GRACE)

        out, _ = proc.communicate(timeout=timeout)
        return proc.returncode, out or ""
    except subprocess.TimeoutExpired:
        try:
            os.killpg(proc.pid, signal.SIGTERM)
        except (ProcessLookupError, PermissionError):
            proc.kill()
        out, _ = proc.communicate()
        raise UnfloaderTimeout(out or "")


class UnfloaderTimeout(Exception):
    """Raised when UNFLoader had to be stopped, carrying whatever it printed."""

    def __init__(self, output: str):
        super().__init__("UNFLoader timed out")
        self.output = output


def doctor() -> int:
    """Check the pieces this needs, and say which one is missing."""
    ok = True

    unfloader = shutil.which("UNFLoader")
    if unfloader:
        print(f"  UNFLoader        {unfloader}")
    else:
        print("  UNFLoader        MISSING -- see README.md")
        ok = False

    if shutil.which("script"):
        print("  script(1)        found")
    else:
        print("  script(1)        MISSING -- util-linux; UNFLoader needs a pty")
        ok = False

    # The cart is an FTDI device. Not finding one is not fatal here -- the
    # console may simply be off -- but it is the first thing to check when an
    # upload fails, so say what we can see.
    try:
        lsusb = subprocess.run(["lsusb"], capture_output=True, text=True, timeout=5)
        ftdi = [l for l in lsusb.stdout.splitlines() if "0403:" in l]
        if ftdi:
            for line in ftdi:
                print(f"  FTDI device      {line.strip()}")
        else:
            print("  FTDI device      none (console off, or cable unplugged)")
    except (OSError, subprocess.SubprocessError):
        print("  FTDI device      could not run lsusb")

    print("  OK" if ok else "  NOT READY")
    return 0 if ok else 1


def build(make_args: list[str]) -> bool:
    print(f"[deploy] make {' '.join(make_args)}".rstrip())
    return subprocess.run(["make", *make_args], cwd=REPO).returncode == 0


def send_reboot(timeout: float) -> bool:
    """Ask the running ROM to hand the console back to the cart menu.

    Returns whether the command was delivered -- not whether the console
    actually rebooted, which nothing on this end can observe.
    """
    print(f"[deploy] sending \"{REBOOT_COMMAND}\" to the running ROM")

    # Typed rather than piped in one go. UNFLoader's bare-mode input thread
    # sleeps for half a second before its first read, and it autodetects the
    # cart after that -- so a command written and closed immediately reaches a
    # session that has not started listening, and the whole thing exits having
    # done nothing. It looks exactly like a ROM that ignored the command.
    #
    # "exit" is UNFLoader's own command for quitting; without it the session
    # sits attached forever. It may well never be read, because by then the
    # console is rebooting and the cart has stopped answering -- which is the
    # success case, and why a broken pipe here is not an error.
    try:
        code, out = drive_unfloader(
            ["UNFLoader", "-b", "-d"],
            lines=[REBOOT_COMMAND, "exit"],
            timeout=timeout,
        )
    except UnfloaderTimeout:
        print("[deploy] UNFLoader did not exit; assuming the command went out")
        return True

    lowered = out.lower()
    if "no flashcart" in lowered or "unable to find" in lowered or "not found" in lowered:
        print("[deploy] no cart answered -- is the console on?")
        print(indent(out))
        return False

    if code != 0:
        # Not treated as a failure. If the command landed, the console is
        # rebooting and the cart stops answering while UNFLoader is still
        # attached -- so a non-zero exit here is as likely to be the success
        # case as the failure one, and nothing on this end can tell them apart.
        print(f"[deploy] UNFLoader exited {code}; the console may already be rebooting")

    return True


def upload(rom: Path, log_seconds: float) -> bool:
    if not rom.exists():
        print(f"[deploy] no ROM at {rom}")
        return False

    args = ["UNFLoader", "-b", "-r", str(rom)]
    if log_seconds > 0:
        args.append("-d")

    print(f"[deploy] uploading {rom.name}" + (f", logging {log_seconds:g}s" if log_seconds else ""))

    # With -d this never returns on its own: it stays attached streaming the
    # ROM's debugf() output. The timeout is the log window, and hitting it is
    # the expected outcome rather than an error.
    try:
        code, out = run_unfloader(args, stdin=None, timeout=log_seconds if log_seconds > 0 else 120)
    except UnfloaderTimeout as expired:
        print(indent(expired.output))
        # Reaching the log window is what was asked for; reaching the 120s cap
        # on a plain upload is not, and looks the same from here. Say so.
        if log_seconds <= 0:
            print("[deploy] upload did not finish within 120s")
            return False
        return True

    print(indent(out))
    return code == 0


def indent(text: str) -> str:
    return "\n".join(f"    {line}" for line in text.strip().splitlines()) or "    (no output)"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--rom", default=DEFAULT_ROM, help="ROM to upload (default: %(default)s)")
    parser.add_argument("--no-build", action="store_true", help="upload what is already built")
    parser.add_argument("--reboot-only", action="store_true", help="return to the cart menu and stop")
    parser.add_argument("--probe", action="store_true",
                        help="ask the running ROM whether the reboot has anything to boot")
    parser.add_argument("--no-reboot", action="store_true",
                        help="skip the reboot; the cart is already at its menu")
    parser.add_argument("--wait", type=float, default=DEFAULT_MENU_WAIT,
                        help="seconds to let the cart menu come up (default: %(default)s)")
    parser.add_argument("--log-seconds", type=float, default=0.0,
                        help="stay attached afterwards and print the ROM's output for this long")
    parser.add_argument("--doctor", action="store_true", help="check the host and exit")
    parser.add_argument("make_args", nargs="*", help="extra arguments for make, e.g. AUTOPLAY=1")
    args = parser.parse_args()

    if args.doctor:
        return doctor()

    if args.probe:
        # Non-destructive: the ROM keeps running and answers over the same link.
        try:
            _, out = drive_unfloader(["UNFLoader", "-b", "-d"],
                                     lines=["probe", "exit"], timeout=20.0)
        except UnfloaderTimeout as expired:
            out = expired.output
        print(indent(out))
        return 0

    if not shutil.which("UNFLoader"):
        print("[deploy] UNFLoader is not on PATH; run --doctor")
        return 1

    if not args.no_build and not args.reboot_only:
        if not build(args.make_args):
            return 1

    if not args.no_reboot:
        delivered = send_reboot(timeout=15.0)
        if delivered:
            print(f"[deploy] waiting {args.wait:g}s for the cart menu")
            time.sleep(args.wait)
        elif args.reboot_only:
            return 1

    if args.reboot_only:
        return 0

    return 0 if upload(REPO / args.rom, args.log_seconds) else 1


if __name__ == "__main__":
    sys.exit(main())
