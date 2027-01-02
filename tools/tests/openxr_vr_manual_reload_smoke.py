#!/usr/bin/env python3
"""Load the guns by hand in VR, against the openQ4 OpenXR test runtime
(requires a staged client built with OpenXR, and retail assets).

Nothing synthesises keyboard or mouse input. The test runtime
(tools/tests/openxr/OpenXRTestRuntime.cpp) moves the two controllers as this
harness feeds it commands, and the harness steers them by the game's own log:
with vr_debug 1 a gun reports where the off hand goes for its magazine, its
loading gate and its bolt or pump (idVRReload::ReportPlaces), so the hand
moves to the stock model's parts, whatever their exact geometry. Console
commands reach the game through a cfg it polls.

Checks, in single player:
- the machinegun: the reload button drops the magazine and the gun stays
  empty; the belt gives a fresh one, which goes in at the gun and leaves it
  ready, as a round was still chambered; emptied by fire, it neither reloads
  itself nor fires, the off hand pulls the magazine out and drops it, and
  after a fresh one the bolt is worked before it fires; no round is lost;
- the shotgun: a short pull leaves the case in place, a full pull ejects it
  once, and only the forward stroke chambers the next shell. Refill an empty
  tube, top it up, then try magazine swaps before and after cocking;
- the hyperblaster, grenade launcher, nailgun, railgun and napalm gun (The
  Awakening's goob gun with --game q4xbase): each
  takes a fresh magazine, the grenade launcher's slide worked when it was
  empty;
- both hands, with either Touch or Steam Frame controllers (--profile);
- the rocket launcher and dark matter gun still cycle their own rounds;
- vr_body 0: the off hand still follows its controller;
- the guide (vr_manualReload 1) names each step in turn; 2 shows none;
- vr_manualReload 0: the reload button plays the stock reload;
- the log carries no errors.

Captures of each step are written beside the log for a look by eye. What
stays unverified without a headset: whether the places and the reach feel
right on real hands, and the haptic strengths
(docs/dev/vr-headset-qualification.md).
"""
from __future__ import annotations

import argparse
import json
import math
import os
from pathlib import Path
import re
import subprocess
import time

from mp_round_remote_smoke import verify_runtime_is_current
from openxr_vr_controller_profiles_smoke import PROFILES
from openxr_vr_touch_smoke import Client, aim, link_awakening_content

ROOT = Path(__file__).resolve().parents[2]

HEAD = (0.0, 1.6, 0.0)
WEAPON_HAND = (0.16, 1.32, -0.32)	# held up in front of the chest
STEP_SECONDS = 0.012				# about one submitted frame
SPEED_M = 1.6						# metres a second the hands move at

WEAPONS = {
    # name: (its slot's impulse, its class)
    "machinegun": (1, "rvWeaponMachinegun"),
    "shotgun": (2, "rvWeaponShotgun"),
    "hyperblaster": (3, "rvWeaponHyperblaster"),
    "grenadelauncher": (4, "rvWeaponGrenadeLauncher"),
    "nailgun": (5, "rvWeaponNailgun"),
    "railgun": (7, "rvWeaponRailgun"),
    "napalmgun": (10, "WeaponNapalmGun"),
    "goobgun": (11, "WeaponGoobGun"),	# The Awakening's
}


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def angles(ahead, up):
    """The runtime's yaw, pitch and roll for a controller aiming along ahead with up above it."""
    yaw, pitch = aim(ahead)
    y, p = math.radians(yaw), math.radians(pitch)
    level = (math.sin(p) * math.sin(y), math.cos(p), math.sin(p) * math.cos(y))
    right = cross(ahead, level)
    return yaw, pitch, math.degrees(math.atan2(dot(up, right), dot(up, level)))


class Player:
    """The game, and the two hands the simulated headset tracks."""

    def __init__(self, client: Client, feed: Path, captures: Path, events: Path, profile: str):
        self.client = client
        self.feed_path = feed
        self.events_path = events
        self.captures = captures
        self.captured: list[str] = []
        self.weapon = "right"
        self.reload_hand = "right" if profile == "frame" else "left"
        self.pose = {}
        self.places = {}

    @property
    def off(self) -> str:
        return "left" if self.weapon == "right" else "right"

    def feed(self, *lines: str):
        with self.feed_path.open("a", encoding="utf-8", newline="\n") as f:
            f.write("".join(line + "\n" for line in lines))

    def send(self, line: str, done: str, timeout: float = 15.0):
        """Feed one command and wait until the runtime has logged done after reading it: a slow
        frame, such as a capture on Vulkan, would otherwise read a press and its release at once."""
        read = f'"command":"{line.split()[0]}"'
        before = self.events_path.stat().st_size
        self.feed(line)
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            with self.events_path.open("rb") as events:
                events.seek(before)
                _, found, after = events.read().decode("utf-8", errors="replace").partition(read)
            if found and done in after:
                return
            time.sleep(0.01)
        raise AssertionError(f"the test runtime did not carry out: {line}")

    def put(self, hand: str, position, turn=(0.0, 0.0, 0.0)):
        self.pose[hand] = (tuple(position), tuple(turn))
        self.feed(f"hand {hand} " + " ".join(f"{v:.4f}" for v in (*position, *turn)))

    def move(self, hand: str, position, turn=(0.0, 0.0, 0.0)):
        """Carry a hand there as an arm would."""
        start, start_turn = self.pose[hand]
        steps = max(4, int(math.dist(start, position) / (SPEED_M * STEP_SECONDS)))
        turns = [((b - a + 180.0) % 360.0) - 180.0 for a, b in zip(start_turn, turn)]
        for k in range(1, steps + 1):
            t = k / steps
            self.put(hand, [a + (b - a) * t for a, b in zip(start, position)], [a + d * t for a, d in zip(start_turn, turns)])
            time.sleep(STEP_SECONDS)
        time.sleep(0.08)

    def button(self, hand: str, name: str, value: float, seconds: float = 0.1):
        self.send(f"button {hand} {name} {value}", "\n")
        time.sleep(seconds)

    def reload_button(self):
        self.button(self.reload_hand, "x", 1)
        self.button(self.reload_hand, "x", 0)

    def grip(self, held: bool):
        self.button(self.off, "squeeze", 1 if held else 0, 0.12)

    def capture(self, name: str):
        path = self.captures / name
        self.captured.append(name)
        self.send(f"capture {path.as_posix()}", '"event":"end_frame"')
        time.sleep(0.12)

    def rest(self):
        x = 0.24 if self.off == "right" else -0.24
        self.move(self.off, (x, 1.28, -0.36))

    def place(self, name: str, away=(0.0, 0.0, 0.0)):
        """The stage pose that puts the off hand on a part of the gun; away moves it by ahead, left, up metres."""
        about, ahead, up = self.places[name]
        stage = lambda v: (-v[1], v[2], -v[0])
        at = tuple(w + o for w, o in zip(self.pose[self.weapon][0], stage(tuple(a + b for a, b in zip(about, away)))))
        return at, angles(stage(ahead), stage(up))

    def reach(self, name: str, away=(0.0, 0.0, 0.0)):
        self.move(self.off, *self.place(name, away))

    def belt(self):
        x = 0.22 if self.off == "right" else -0.22
        self.move(self.off, (x, 0.95, -0.02), (0.0, -60.0, 0.0))

    def expect(self, pattern: str, mark: int, what: str, timeout: float = 3.0):
        found = self.client.wait(pattern, mark, timeout)
        told = [line for line in self.client.since(mark).splitlines() if not line.startswith("execing vr_")]
        assert found, f"{what}: no {pattern!r} in\n" + "\n".join(told[-25:])
        return found

    def draw(self, name: str):
        impulse, kind = WEAPONS[name]
        self.client.console(["_impulse0"])
        time.sleep(1.2)
        mark = self.client.mark()
        self.client.console([f"_impulse{impulse}"])
        drawn = self.expect(rf"VR reload: {kind} is loaded by hand, (\d+) in it", mark, f"{name} drawn", 8.0)
        time.sleep(1.5)
        self.places = {}
        vector = r"(-?[\d.]+) (-?[\d.]+) (-?[\d.]+)"
        for m in re.finditer(rf"VR reload place ([a-z ]+): {vector}, ahead {vector}, up {vector}", self.client.since(mark)):
            values = [float(v) for v in m.groups()[1:]]
            self.places[m.group(1)] = (values[0:3], values[3:6], values[6:9])
        assert self.places, f"{name} reported no places"
        return int(drawn.group(1))

    def step(self, name: str, mark: int, timeout: float = 3.0):
        """The step's log line: rounds in the gun, rounds carried, whether it can fire."""
        found = self.expect(rf"VR reload {name}: (\d+) in the gun, (-?\d+) carried(, ready)?", mark, f"reload {name}", timeout)
        return int(found.group(1)), int(found.group(2)), bool(found.group(3))

    def take_fresh(self, shot: str | None = None):
        """A fresh magazine from the belt into the open gun."""
        mark = self.client.mark()
        self.belt()
        self.expect(r"VR haptic reload pouch: off hand", mark, "the belt is felt")
        self.grip(True)
        carried = self.step("take", mark)[1]
        self.reach("magazine", (0.0, 0.0, -0.20))
        if shot:
            time.sleep(0.2)
            self.capture(shot)
        assert "VR reload seat" not in self.client.since(mark), "20 cm below the gun nothing goes in"
        self.reach("magazine")
        seated = self.step("seat", mark)
        self.grip(False)
        assert seated[1] == carried, f"rounds were lost: {carried} carried, then {seated[1]}"
        return seated

    def work_action(self, prefix: str = "", shot: str | None = None):
        mark = self.client.mark()
        self.reach("action")
        self.grip(True)
        self.expect(r"VR reload grab:", mark, "the action is grabbed")
        self.reach("action back")
        self.step("action back", mark)
        if shot:
            self.capture(shot)
        self.grip(False)
        return self.step("action shut", mark)

    def guided(self, mark: int, steps: list[str]):
        """The reload guide showed these steps, in order; some may have passed too quickly to show."""
        self.expect(r"VR reload guide: done", mark, "the guide ends")
        shown = re.findall(r"VR reload guide: ([^\r\n]+)", self.client.since(mark))
        order = [steps.index(step) for step in shown if step in steps]
        assert order == sorted(order) and set(shown) <= set(steps), f"the guide went {shown}, not {steps}"
        assert {steps[0], steps[-1]} <= set(shown) and len(set(shown)) >= len(steps) - 2, f"the guide showed only {shown} of {steps}"

    def swap(self, name: str):
        """Eject and load a gun with rounds left in it."""
        mark = self.client.mark()
        self.reload_button()
        clip, carried, ready = self.step("eject", mark)
        assert clip == 0 and not ready, f"{name}: ejected, yet {clip} rounds in it"
        time.sleep(0.5)
        self.capture(f"{name}_open")
        clip, after, ready = self.take_fresh(f"{name}_fresh")
        assert after == carried and clip > 0 and ready, f"{name}: {clip} in it, {after} of {carried} carried, ready {ready}"
        self.capture(f"{name}_seated")
        self.rest()
        return clip, carried

    def shoot(self, seconds: float):
        self.button(self.weapon, "trigger", 1, seconds)
        self.button(self.weapon, "trigger", 0)


def machinegun(player: Player, prefix: str, drain: bool):
    client = player.client
    player.draw("machinegun")
    player.capture(f"{prefix}_ready")
    player.shoot(0.4)
    clip, carried = player.swap(prefix)
    if not drain:
        return
    # run it dry: it neither reloads itself nor fires
    guided = mark = client.mark()
    player.shoot(clip * 0.1 + 2.0)
    time.sleep(0.5)
    assert "VR haptic reload:" not in client.since(mark), "the gun reloaded itself"
    mark = client.mark()
    player.shoot(0.2)
    player.expect(r"VR haptic reload dry fire: weapon hand", mark, "an empty gun clicks")
    time.sleep(0.4)
    player.capture(f"{prefix}_guide_out")
    # out by hand
    player.reach("magazine")
    player.grip(True)
    player.expect(r"VR reload grab:", mark, "the magazine is grabbed")
    player.capture(f"{prefix}_grabbed")
    player.reach("magazine", (0.0, 0.0, -0.16))
    player.step("pull", mark)
    player.capture(f"{prefix}_pulled")
    player.grip(False)
    player.step("drop", mark)
    player.capture(f"{prefix}_dropped")
    clip, carried, ready = player.take_fresh()
    assert clip > 0 and not ready, f"loaded from empty it must wait for its bolt (ready {ready})"
    mark = client.mark()
    player.shoot(0.2)
    player.expect(r"VR haptic reload dry fire: weapon hand", mark, "an uncocked gun clicks")
    clip, after, ready = player.work_action(shot=f"{prefix}_bolt")
    assert ready and after == carried, f"the bolt readies it: {clip}, {after} of {carried}, ready {ready}"
    player.guided(guided, ["magazine out, 1 of 4", "open the hand, 1 of 4", "from the belt, 2 of 4", "to the gun, 3 of 4",
                           "open the hand, 4 of 4", "action back, 4 of 4", "action forward, 4 of 4", "done"])
    player.rest()


def dry_trigger(player: Player):
    mark = player.client.mark()
    player.shoot(0.2)
    player.expect(r"VR haptic reload dry fire: weapon hand", mark, "the trigger clicks")
    assert "VR shot " not in player.client.since(mark), "a dry trigger fired a shot"


def pump(player: Player, remaining: int, prefix: str = "", direct: bool = False):
    """One spent case, one return stroke and no change in ammunition."""
    client = player.client
    mark = client.mark()
    player.reach("action")
    player.grip(True)
    if direct:
        player.expect(r"VR reload grab:", mark, "the pump can be grabbed without bracing")
    else:
        player.expect(r"OpenXR: two-handed aim held", mark, "the pump is the foregrip")
    if prefix:
        player.capture(f"{prefix}_held")
        front, back = player.places["action"][0], player.places["action back"][0]
        player.reach("action", tuple(0.35 * (b - a) for a, b in zip(front, back)))
        dry_trigger(player)
        assert "VR reload action back:" not in client.since(mark), "a short pull opened the gun"
    player.reach("action back", (-0.02, 0.0, 0.0))
    clip, carried, ready = player.step("action back", mark)
    assert clip == remaining and not ready, f"pump open with {clip} shells, expected {remaining}, ready {ready}"
    assert player.step("case out", mark) == (clip, carried, False)
    if prefix:
        player.capture(f"{prefix}_pumped")
        dry_trigger(player)
    assert "VR reload action shut:" not in client.since(mark), "the pump closed without a forward stroke"
    player.reach("action")
    assert player.step("action shut", mark) == (clip, carried, clip > 0), "pumping changed ammunition or readiness"
    player.grip(False)
    events = re.findall(r"VR reload (action back|case out|action shut):", client.since(mark))
    assert events == ["action back", "case out", "action shut"], f"one pump cycle expected, got {events}"
    return carried


def shotgun(player: Player, prefix: str):
    client = player.client
    full = player.draw("shotgun")
    assert "gate" in player.places and "magazine" not in player.places, "the standard shotgun needs its loading gate"
    assert full >= 4, f"expected at least four shells, got {full}"
    # Work the pump after every shot except the last, then refill the empty tube.
    carried = None
    for remaining in range(full - 1, -1, -1):
        start = client.mark()
        player.shoot(0.6)
        player.expect(r"VR shot ", start, "a chambered shotgun fires")
        if remaining == 0:
            dry_trigger(player)
            break
        first = remaining == full - 1
        if first:
            dry_trigger(player)
        after = pump(player, remaining, prefix if first else "")
        assert carried is None or after == carried - 1, "each shot costs one shell"
        carried = after
        if first:
            player.guided(start, ["action back, 1 of 1", "action forward, 1 of 1", "done"])
    for before in range(0, full, 4):
        count = min(full - before, 4)
        load_shells(player, prefix, before, count, carried - 1)
        if before == 0:
            dry_trigger(player)
            assert pump(player, count) == carried - 1, "loading and pumping spent ammunition"
    player.rest()


def load_shells(player: Player, prefix: str, before: int, count: int, carried: int):
    client = player.client
    mark = client.mark()
    player.reload_button()
    player.belt()
    player.expect(r"VR haptic reload pouch: off hand", mark, "the belt is felt")
    player.grip(True)
    assert player.step("take", mark) == (before, carried, before > 0)
    player.reach("gate", (0.0, 0.0, -0.22))
    if not before:
        player.capture(f"{prefix}_shell")
    assert "VR reload shell" not in client.since(mark), "22 cm below the gate no shell goes in"
    player.reach("gate")
    player.expect(rf"VR reload shell: {before + count} in the gun", mark, "the whole handful goes in")
    if not before:
        player.capture(f"{prefix}_gate")
    player.grip(False)
    shells = re.findall(r"VR reload shell: (\d+) in the gun, (\d+) carried(, ready)?", client.since(mark))
    assert [int(s[0]) for s in shells] == list(range(before + 1, before + count + 1)), f"one shell at a time: {shells}"
    assert all(int(s[1]) == carried and bool(s[2]) == (before > 0) for s in shells), f"loading changed readiness: {shells}"
    assert "VR reload eject" not in client.since(mark), "a tube has nothing to eject"


def modded_shotgun(player: Player, prefix: str):
    """Swap once with a spent case and once with a live round."""
    client = player.client
    player.draw("shotgun")
    assert "magazine" in player.places and "gate" not in player.places, "the upgraded shotgun takes magazines"
    player.shoot(0.6)
    mark = client.mark()
    player.reload_button()
    _, carried, ready = player.step("eject", mark)
    assert not ready
    clip, after, ready = player.take_fresh()
    assert clip > 0 and carried == after and not ready, "a fresh magazine cannot clear a spent case"
    dry_trigger(player)
    client.console(["vr_twoHanded 0"])
    assert pump(player, clip, prefix, direct=True) == carried
    client.console(["vr_twoHanded 1"])
    player.shoot(0.6)
    assert pump(player, clip - 1) == carried - 1
    player.swap(prefix)


def empty_grenade_launcher(player: Player, prefix: str):
    """Emptied by fire, a fresh drum leaves its slide to be worked."""
    client = player.client
    player.shoot(9.0)
    mark = client.mark()
    player.shoot(0.2)
    player.expect(r"VR haptic reload dry fire: weapon hand", mark, "an empty launcher clicks")
    player.reload_button()
    player.step("eject", mark)
    clip, carried, ready = player.take_fresh()
    assert clip > 0 and not ready, f"loaded from empty it must wait for its slide (ready {ready})"
    player.capture(f"{prefix}_rack")
    clip, after, ready = player.work_action(shot=f"{prefix}_slide")
    assert ready and after == carried, f"the slide readies it: {clip}, {after} of {carried}, ready {ready}"
    player.rest()


def self_loading(player: Player):
    """Single-round weapons with no magazine to swap must still cycle after firing."""
    client = player.client
    for slot, name in ((6, "rocket launcher"), (9, "dark matter gun")):
        client.console(["_impulse0"])
        time.sleep(1.2)
        start = client.mark()
        client.console([f"_impulse{slot}"])
        time.sleep(2.0)
        for shot in range(2):
            deadline = time.monotonic() + 12.0
            while True:
                mark = client.mark()
                client.console(["testMission player1"])
                player.expect(rf"testMissionPlayer: .* weapon={slot}\b", mark, f"{name} selected")
                if re.search(r"testMissionWeapon: clip=1 capacity=1 .* ready=1 reloading=0", client.since(mark)):
                    break
                assert time.monotonic() < deadline, f"{name} never cycled for shot {shot + 1}"
                time.sleep(0.2)
            mark = client.mark()
            player.button(player.weapon, "trigger", 1)
            player.expect(r"VR shot projectile ", mark, f"{name} fires", 6.0)
            player.button(player.weapon, "trigger", 0)
            time.sleep(1.0)
        assert "VR reload:" not in client.since(start), f"{name} unexpectedly needs manual loading"


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--basepath", type=Path, required=True, help="installed retail Quake 4 assets")
    parser.add_argument("--game", choices=("baseoq4", "q4xbase"), default="baseoq4",
                        help="the campaign: baseoq4 (Quake 4) or q4xbase (The Awakening)")
    parser.add_argument("--awakening-content", type=Path,
                        help="with --game q4xbase: The Awakening's installed content (default: .home/q4xbase)")
    parser.add_argument("--runtime-dir", type=Path, default=ROOT / ".install")
    parser.add_argument("--build-dir", type=Path, default=ROOT / "builddir",
                        help="build directory holding openq4_xr_test_runtime.json")
    parser.add_argument("--executable-name")
    parser.add_argument("--output-dir", type=Path)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--render-api", choices=("gl", "vulkan"), default="gl")
    parser.add_argument("--eye-size", default="800x880")
    parser.add_argument("--profile", choices=("touch", "frame"), default="touch")
    parser.add_argument("--set", action="append", default=[], metavar="CVAR=VALUE", help="set a CVar for the run")
    parser.add_argument("--trials", default="right,guns,left,automatic,body0,off",
                        help="comma-separated: right, guns, left, automatic, body0, off (default: all)")
    options = parser.parse_args(argv)
    trials = options.trials.split(",")
    unknown = set(trials) - {"right", "left", "guns", "automatic", "body0", "off"}
    if unknown:
        parser.error(f"unknown reload trials: {sorted(unknown)}")

    staged = options.runtime_dir.resolve()
    executable = options.executable_name or ("openQ4-client_x64.exe" if os.name == "nt" else "openQ4-client_x64")
    manifest = (options.build_dir / "openq4_xr_test_runtime.json").resolve()
    if not (staged / executable).is_file() or not options.basepath.is_dir():
        parser.error("a staged client and installed Quake 4 assets are required")
    if not manifest.is_file():
        parser.error(f"the OpenXR test runtime is not built: {manifest}")
    verify_runtime_is_current(staged, executable, build_dir=options.build_dir)

    profile = (options.output_dir or ROOT / ".tmp/openxr-vr-manual-reload").resolve()
    if profile == staged or staged in profile.parents or profile in staged.parents:
        parser.error("output and staged runtime directories must not overlap")
    game_dir = profile / options.game
    captures = profile / "captures"
    game_dir.mkdir(parents=True, exist_ok=True)
    captures.mkdir(exist_ok=True)
    if options.game == "q4xbase":
        source = (options.awakening_content or ROOT / ".home/q4xbase").resolve()
        if not (source / "maps").is_dir():
            parser.error(f"The Awakening's content was not found: {source} (--awakening-content)")
        link_awakening_content(source, game_dir)
    for stale in [*captures.glob("*.tga"), *captures.glob("*.png"), profile / "feed.txt", profile / "xr.jsonl", game_dir / "logs/openq4.log"]:
        stale.unlink(missing_ok=True)
    (profile / "feed.txt").write_text("", encoding="utf-8")
    (profile / "xr_script.txt").write_text(f"1 feed {(profile / 'feed.txt').as_posix()}\n", encoding="utf-8")
    (game_dir / "vr_touch_cmd.cfg").write_text("\n", encoding="utf-8")
    (game_dir / "vr_reload_loop.cfg").write_text("exec vr_touch_cmd.cfg\nwaitMsec 50\nexec vr_reload_loop.cfg\n", encoding="utf-8")
    (game_dir / "openxr_vr_reload.cfg").write_text("\n".join([
        "waitMsec 2000", "god", "notarget", "give weapons", "give ammo", "echo VR_RELOAD_READY", "exec vr_reload_loop.cfg",
    ]) + "\n", encoding="utf-8")

    launches = json.loads((ROOT / ".vscode/launch.json").read_text(encoding="utf-8"))
    launch_name = "(SP) Awakening main menu — GL" if options.game == "q4xbase" else "(SP) Main menu — GL"
    launch = next(c for c in launches["configurations"] if c["name"] == launch_name)
    args = [a.replace("${workspaceFolder}", str(ROOT)) for a in launch["args"]]
    settings = {
        "in_mouse": "0", "in_joystick": "0",
        "r_fullscreen": "0", "r_borderless": "0", "r_borderlessDefaultMigrated": "1",
        "r_hiddenWindow": "1", "r_windowWidth": "1280", "r_windowHeight": "720",
        "r_mode": "-1", "r_customWidth": "1280", "r_customHeight": "720",
        "r_swapInterval": "0", "com_maxfps": "60", "s_noSound": "1",
        "win_allowMultipleInstances" if os.name == "nt" else "sys_allowMultipleInstances": "1",
        "fs_basepath": str(options.basepath.resolve()),
        "fs_savepath": str(profile), "fs_devpath": str(profile),
        "g_autoExecAfterMapLoad": "openxr_vr_reload.cfg", "g_autoExecAfterMapLoadDelayMs": "1000",
        "g_autoSkipCinematics": "1", "com_skipLoadingContinue": "1",
        "com_loadingContinueAutoAdvance": "1", "com_allowConsole": "1",
        "vr_enable": "1", "vr_setupDone": "1", "vr_debug": "1", "vr_aimMode": "1", "vr_turnMode": "0",
        "vr_leftHanded": "0", "vr_body": "2", "vr_hudMode": "1", "vr_twoHanded": "1", "vr_hapticStrength": "1",
        "vr_hapticEvents": "1", "vr_manualReload": "1", "vr_aimLaser": "0", "vr_roomScale": "1", "r_renderApi": options.render_api,
        **dict(pair.split("=", 1) for pair in options.set),
    }
    for key, value in settings.items():
        args += ["+set", key, value]
    args += ["+map", "game/m04_prison" if options.game == "q4xbase" else "game/airdefense2"]
    command = [str(staged / executable), *args]
    (profile / "command.json").write_text(json.dumps(command, indent=2), encoding="utf-8")
    environment = {k: v for k, v in os.environ.items() if not k.startswith("OPENQ4_XR_TEST_")}
    environment.update({
        "XR_RUNTIME_JSON": str(manifest),
        "OPENQ4_XR_TEST_LOG": str(profile / "xr.jsonl"),
        "OPENQ4_XR_TEST_SCRIPT": str(profile / "xr_script.txt"),
        "OPENQ4_XR_TEST_EYE_SIZE": options.eye_size,
        "OPENQ4_XR_TEST_RATE": "90",
        "OPENQ4_XR_TEST_PROFILE": PROFILES[options.profile],
    })
    startup = None
    if os.name == "nt":
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
    process_log = (profile / "process.log").open("w", encoding="utf-8")
    process = subprocess.Popen(command, cwd=staged, stdout=process_log, stderr=subprocess.STDOUT,
                               env=environment, startupinfo=startup)
    client = Client(game_dir / "logs/openq4.log", game_dir, process)
    player = Player(client, profile / "feed.txt", captures, profile / "xr.jsonl", options.profile)
    try:
        assert client.wait(r"VR_RELOAD_READY", 0, options.timeout), "gameplay was never reached"
        assert "OpenXR: presenting to the headset" in client.text(), "the session never began"
        assert f"OpenXR: controllers {PROFILES[options.profile]}" in client.text(), "wrong OpenXR controller profile"
        # look down at the gun a little
        player.feed(f"head 0 -22 0 {HEAD[0]} {HEAD[1]} {HEAD[2]}")

        def hold(weapon: str):
            client.console(["_impulse0", f"vr_leftHanded {int(weapon == 'left')}", "give ammo"])
            player.weapon = weapon
            x = WEAPON_HAND[0] if weapon == "right" else -WEAPON_HAND[0]
            player.put(weapon, (x, WEAPON_HAND[1], WEAPON_HAND[2]))
            player.put(player.off, (0.24 if player.off == "right" else -0.24, 1.28, -0.36))
            time.sleep(0.5)

        hands = [hand for hand in ("right", "left") if hand in trials]
        # Run both hands at the loading gate before installing the permanent upgrade.
        for hand in hands:
            hold(hand)
            shotgun(player, f"{hand}_sg")
        if hands:
            client.console(["_impulse0", "give wpmod_shotgun_ammo"])
            time.sleep(1.0)
        for hand in hands:
            hold(hand)
            modded_shotgun(player, f"{hand}_sg_magazine")
            machinegun(player, f"{hand}_mg", True)
        if "guns" in trials:
            other_campaign = "napalmgun" if options.game == "q4xbase" else "goobgun"
            for hand in ("right", "left"):
                hold(hand)
                for name in WEAPONS:
                    if name in ("machinegun", "shotgun", other_campaign):
                        continue
                    prefix = f"{hand}_{name}"
                    player.draw(name)
                    player.capture(f"{prefix}_ready")
                    player.shoot(1.5 if name == "nailgun" else 0.15)  # its barrels spin up first
                    time.sleep(2.0)
                    player.swap(prefix)
                    if name == "grenadelauncher":
                        empty_grenade_launcher(player, prefix)
        if "automatic" in trials:
            hold("right")
            self_loading(player)
        if "body0" in trials or "off" in trials:
            hold("right")
        if "body0" in trials:
            client.console(["_impulse0", "vr_body 0"])
            time.sleep(1.0)
            machinegun(player, "body0_mg", False)
            client.console(["vr_body 2"])
        if "off" in trials:
            client.console(["vr_manualReload 2"])
            player.draw("machinegun")
            player.shoot(0.4)
            mark = client.mark()
            player.reload_button()
            player.step("eject", mark)
            time.sleep(1.5)
            player.capture("unguided")
            assert "VR reload guide:" not in client.since(mark), "without the guide none shows"
            client.console(["vr_manualReload 0", "_impulse0"])
            time.sleep(1.2)
            client.console(["_impulse1"])
            time.sleep(2.0)
            player.shoot(0.4)
            mark = client.mark()
            player.reload_button()
            player.expect(r"VR haptic reload: off hand", mark, "the stock reload plays", 6.0)
            time.sleep(3.0)
            assert not re.search(r"VR reload [a-z ]+:", client.since(mark)), "with the setting off nothing is loaded by hand"
        (game_dir / "vr_touch_cmd.cfg").write_text("echo VR_RELOAD_COMPLETE\nquit\n", encoding="utf-8")
        process.wait(timeout=90)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=30)
        process_log.close()

    log = client.text()
    assert process.returncode == 0 and "VR_RELOAD_COMPLETE" in log, f"reload run failed (exit {process.returncode})"
    gameplay = log.partition("VR_RELOAD_READY")[2].partition("VR_RELOAD_COMPLETE")[0]
    assertions = [line for line in gameplay.splitlines() if "ASSERTION FAILED" in line]
    assert not assertions, f"assertions during the reload trials: {assertions[:5]}"
    errors = re.findall(r"[^\n]*(?:FATAL|ERROR:|OpenXR: [^\n]* failed|Unknown command)[^\n]*", log)
    assert not errors, f"errors in the log: {errors[:5]}"
    print(json.dumps({"status": "pass", "game": options.game, "profile": options.profile, "trials": trials,
                      "captures": player.captured}, indent=2))


if __name__ == "__main__":
    main()
