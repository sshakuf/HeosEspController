#!/usr/bin/env python3
"""Interactive terminal remote for the Marantz receiver (zones + playback).

Behaves the way the ESP32 remote is designed to: the shared volume keys
move every zone that is ON and never touch a zone that is OFF, and no
volume above the cap is ever sent.

  python3 tools/remote.py                 discover the receiver and open the menu
  python3 tools/remote.py --host IP       skip discovery
  python3 tools/remote.py --max 70        raise the volume cap (default 60)
  python3 tools/remote.py --once          print the status screen and exit

Standard library only. The screen updates live when the receiver is
changed from somewhere else (front panel, app, IR remote).
"""
import argparse
import select
import socket
import sys
import termios
import time
import tty
from urllib.parse import parse_qs

from heos_probe import AVR_PORT, Heos, HeosError, discover, parse_zones

ZONE_NAMES = {"main": "Main zone", "z2": "Zone 2"}
POWER_CMD = {"main": "ZM", "z2": "Z2"}
VOLUME_CMD = {"main": "MV", "z2": "Z2"}
MUTE_CMD = {"main": "MU", "z2": "Z2MU"}
QUERIES = ["ZM?", "MV?", "MU?", "Z2?", "Z2MU?"]

MENU = """\
  1  Main zone on/off          2  Zone 2 on/off
  +  louder (zones that are on)    -  quieter (zones that are on)
  u  Main louder   j  Main quieter   m  Main mute
  i  Zone 2 louder k  Zone 2 quieter n  Zone 2 mute
  v  set an exact volume
  p  play/pause    >  next track     <  previous track
  r  refresh       q  quit"""


class Remote:
    def __init__(self, host, cap):
        self.host = host
        self.cap = cap
        self.zones = {"main": {}, "z2": {}}
        self.play_state = None
        self.name = "Receiver"
        self.pid = None
        self.note = ""
        self.avr = socket.create_connection((host, AVR_PORT), timeout=5)
        self.avr_buf = b""
        self.heos = None
        try:
            self.heos = Heos(host)
            _, players, _ = self.heos.command("player/get_players")
            me = next((p for p in players if p.get("ip") == host), players[0])
            self.pid, self.name = me["pid"], me["name"]
            self.heos.command("system/register_for_change_events", enable="on")
            self.refresh_play_state()
        except (OSError, HeosError, IndexError, TypeError) as e:
            self.heos = None
            self.note = f"Playback controls unavailable ({e})"
        self.avr_send(*QUERIES)

    # --- receiver control port -------------------------------------------
    def avr_send(self, *commands):
        for c in commands:
            self.avr.sendall(c.encode("ascii") + b"\r")
            time.sleep(0.15)  # the receiver drops commands sent back to back

    def avr_read(self):
        """Take in whatever the receiver has sent. False if it hung up."""
        data = self.avr.recv(4096)
        if not data:
            return False
        self.avr_buf += data
        *lines, self.avr_buf = self.avr_buf.split(b"\r")
        update = parse_zones([l.decode("ascii", "replace") for l in lines if l])
        for zone, fields in update.items():
            self.zones[zone].update(fields)
        return True

    def settle(self, seconds=0.6):
        """Read receiver replies for a moment so the next screen is current."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if select.select([self.avr], [], [], 0.1)[0] and not self.avr_read():
                raise ConnectionError("receiver closed the connection")

    # --- actions ------------------------------------------------------------
    def is_on(self, zone):
        return self.zones[zone].get("power") == "on"

    def toggle_power(self, zone):
        turn = "OFF" if self.is_on(zone) else "ON"
        self.avr_send(POWER_CMD[zone] + turn)
        self.note = f"{ZONE_NAMES[zone]} {turn.lower()}"
        self.settle(1.5)  # powering a zone takes a moment to report
        self.avr_send(*QUERIES)

    def set_volume(self, zone, level):
        """Send an absolute volume; refuses for an OFF zone and above the cap."""
        if not self.is_on(zone):
            self.note = f"{ZONE_NAMES[zone]} is off, volume not changed"
            return False
        top = min(self.cap, int(self.zones["main"].get("max", 98)))
        level = max(0, min(top, int(level)))
        self.avr_send(f"{VOLUME_CMD[zone]}{level:02d}")
        return True

    def nudge(self, zones, step):
        moved = []
        for zone in zones:
            current = self.zones[zone].get("volume")
            if current is None:
                continue
            if self.set_volume(zone, int(current) + step):
                moved.append(ZONE_NAMES[zone])
        if moved:
            self.note = ("Louder: " if step > 0 else "Quieter: ") + ", ".join(moved)
        elif len(zones) > 1:
            self.note = "Both zones are off, volume not changed"

    def toggle_mute(self, zone):
        if not self.is_on(zone):
            self.note = f"{ZONE_NAMES[zone]} is off, mute not changed"
            return
        turn = "OFF" if self.zones[zone].get("mute") == "on" else "ON"
        self.avr_send(MUTE_CMD[zone] + turn)
        self.note = f"{ZONE_NAMES[zone]} mute {turn.lower()}"

    def refresh_play_state(self):
        fields, _, _ = self.heos.command("player/get_play_state", pid=self.pid)
        self.play_state = fields.get("state")

    def playback(self, action):
        if not self.heos:
            self.note = "Playback controls unavailable"
            return
        try:
            if action == "toggle":
                new = "pause" if self.play_state == "play" else "play"
                self.heos.command("player/set_play_state", pid=self.pid, state=new)
            else:
                self.heos.command(f"player/play_{action}", pid=self.pid)
            self.refresh_play_state()
            self.note = f"Playback: {self.play_state}"
        except HeosError as e:
            self.note = str(e)

    def heos_events(self):
        """Handle change events waiting on the HEOS connection."""
        msg = self.heos.read_line()
        while True:
            heos = msg.get("heos", {})
            if heos.get("command") == "event/player_state_changed":
                fields = parse_qs(heos.get("message", ""))
                if fields.get("pid", [""])[0] == str(self.pid):
                    self.play_state = fields.get("state", [self.play_state])[0]
            if b"\r\n" not in self.heos.buf:
                break
            msg = self.heos.read_line()

    # --- screen -------------------------------------------------------------
    def screen(self):
        out = [f"{self.name}  ({self.host})   volume cap {self.cap}", ""]
        for key, zone in (("1", "main"), ("2", "z2")):
            s = self.zones[zone]
            power = s.get("power", "?").upper()
            vol = s.get("volume", "?")
            vol = f"{vol:g}" if isinstance(vol, float) else vol
            mute = "  MUTED" if s.get("mute") == "on" else ""
            mark = "●" if power == "ON" else "○"
            out.append(f"  {mark} {key}  {ZONE_NAMES[zone]:<10} {power:<3}  volume {vol}{mute}")
        out.append(f"       Playback   {self.play_state or 'unavailable'}")
        out += ["", MENU, "", f"  {self.note}" if self.note else ""]
        return "\n".join(out)


def ask(prompt, fd, cooked):
    """Line input while the terminal is otherwise in single-key mode."""
    raw = termios.tcgetattr(fd)
    termios.tcsetattr(fd, termios.TCSADRAIN, cooked)
    try:
        return input(prompt).strip()
    except EOFError:
        return ""
    finally:
        termios.tcsetattr(fd, termios.TCSADRAIN, raw)


def handle_key(r, key, fd, cooked):
    if key == "1":
        r.toggle_power("main")
    elif key == "2":
        r.toggle_power("z2")
    elif key in "+=":
        r.nudge(["main", "z2"], +1)
    elif key in "-_":
        r.nudge(["main", "z2"], -1)
    elif key in "uj":
        r.nudge(["main"], +1 if key == "u" else -1)
    elif key in "ik":
        r.nudge(["z2"], +1 if key == "i" else -1)
    elif key == "m":
        r.toggle_mute("main")
    elif key == "n":
        r.toggle_mute("z2")
    elif key == "v":
        which = ask("\n  Which zone? 1 = Main, 2 = Zone 2: ", fd, cooked)
        zone = {"1": "main", "2": "z2"}.get(which)
        level = ask(f"  Volume 0-{r.cap}: ", fd, cooked) if zone else ""
        if zone and level.isdigit() and int(level) <= r.cap:
            if r.set_volume(zone, int(level)):
                r.note = f"{ZONE_NAMES[zone]} volume set to {int(level)}"
        else:
            r.note = "Nothing changed"
    elif key == "p":
        r.playback("toggle")
    elif key in ">.":
        r.playback("next")
    elif key in "<,":
        r.playback("previous")
    elif key == "r":
        r.avr_send(*QUERIES)
        r.note = "Refreshed"
    else:
        return
    r.settle()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", help="receiver IP; skips discovery")
    ap.add_argument("--max", type=int, default=60, help="highest volume ever sent (default 60)")
    ap.add_argument("--once", action="store_true", help="print the status screen and exit")
    a = ap.parse_args()

    host = a.host
    if not host:
        print("Looking for the receiver...")
        found = discover()
        if not found:
            print("No receiver answered. Try --host IP.", file=sys.stderr)
            return 1
        host = found[0]

    try:
        r = Remote(host, a.max)
        r.settle(1.0)
    except OSError as e:
        print(f"Could not connect to {host}: {e}", file=sys.stderr)
        return 1

    if a.once or not sys.stdin.isatty():
        print(r.screen())
        return 0

    fd = sys.stdin.fileno()
    cooked = termios.tcgetattr(fd)
    tty.setcbreak(fd)
    try:
        while True:
            sys.stdout.write("\033[2J\033[H" + r.screen() + "\n")
            sys.stdout.flush()
            watch = [sys.stdin, r.avr] + ([r.heos.sock] if r.heos else [])
            ready = select.select(watch, [], [])[0]
            if r.avr in ready and not r.avr_read():
                raise ConnectionError("receiver closed the connection")
            if r.heos and r.heos.sock in ready:
                r.heos_events()
            if sys.stdin in ready:
                key = sys.stdin.read(1)
                if key in ("q", "\x1b"):
                    break
                handle_key(r, key, fd, cooked)
    except KeyboardInterrupt:
        pass
    except (ConnectionError, HeosError, OSError) as e:
        termios.tcsetattr(fd, termios.TCSADRAIN, cooked)
        print(f"\nLost the receiver: {e}", file=sys.stderr)
        return 1
    finally:
        termios.tcsetattr(fd, termios.TCSADRAIN, cooked)
    return 0


if __name__ == "__main__":
    sys.exit(main())
