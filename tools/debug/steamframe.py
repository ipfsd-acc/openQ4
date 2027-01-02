#!/usr/bin/env python3
"""Install or launch the openQ4 debug APK in Steam Frame's Lepton container."""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[2]
APK = ROOT / "builddir/android-apk-steamframe/app/outputs/apk/debug/app-debug.apk"
PACKAGE = "com.darkmatter.openq4.steamframe"
ACTIVITY = f"{PACKAGE}/com.darkmatter.openq4.LauncherActivity"


def adb(*args: str, timeout: int = 30) -> str:
    result = subprocess.run(["adb", *args], capture_output=True, text=True, timeout=timeout)
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or result.stdout.strip() or "adb failed")
    return result.stdout.strip()


def run(action: str, serial: str) -> None:
    if action == "install" and not APK.is_file():
        raise RuntimeError(f"Build the Steam Frame debug APK first. Missing {APK}")
    # A USB serial without the forwarded port points to SteamOS, outside Lepton.
    host, _, port = serial.rpartition(":")
    if not host or not port.isdecimal() or not 1 <= int(port) <= 65535:
        raise ValueError("Use a Lepton host and port, e.g. frame:5555 or localhost:5555.")
    target = ("-s", serial)
    connection = adb("connect", serial)
    if not connection.startswith(("connected to ", "already connected to ")):
        raise RuntimeError(f"{connection}. Start Lepton Development and check OPENQ4_LEPTON_SERIAL.")
    if action == "install":
        print(f"Installing {APK.name} on {serial}...", flush=True)
        print(adb(*target, "install", "-r", str(APK), timeout=300))
        return
    # The normal launcher validates the player's data and only honors the
    # diagnostic mode extra in debuggable builds. Never start SDL directly.
    info = adb(*target, "shell", "dumpsys", "package", PACKAGE)
    if "DEBUGGABLE" not in info:
        raise RuntimeError(f"Install the Steam Frame debug APK on {serial} before launching from VS Code.")
    result = adb(*target, "shell", "am", "start", "-W", "-n", ACTIVITY,
                 "--es", "diagnostic_launch", action)
    if "Status: ok" not in result.splitlines():
        raise RuntimeError(f"Android could not start openQ4.\n{result}")
    print(f"Requested openQ4 {action.upper()} on {serial}. Complete any first-run setup in the headset.")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("install", "sp", "mp"))
    parser.add_argument("--serial", default=os.environ.get("OPENQ4_LEPTON_SERIAL", "frame:5555"))
    args = parser.parse_args()
    try:
        run(args.action, args.serial)
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"Steam Frame launch failed. {error}\n")


if __name__ == "__main__":
    main()
