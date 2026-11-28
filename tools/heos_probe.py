#!/usr/bin/env python3
"""Explore HEOS speakers from the Mac before writing firmware.

Standard library only. Talks the HEOS CLI protocol (TCP 1255) directly.

  heos_probe.py discover
  heos_probe.py status                      players, groups, volumes, play state
  heos_probe.py vol PID [LEVEL]             get / set room volume (0-100)
  heos_probe.py gvol GID [LEVEL]            get / set group volume (0-100)
  heos_probe.py mute PID [on|off]
  heos_probe.py group PID[,PID...]          first pid is leader; one pid = ungroup
  heos_probe.py state PID [play|pause|stop]
  heos_probe.py next PID
  heos_probe.py listen                      print change events until Ctrl-C
  heos_probe.py raw 'player/get_players'    any command, printed as raw JSON

Receiver zones (Denon/Marantz control port, TCP 23):
  heos_probe.py zones                       power / volume / mute of both zones
  heos_probe.py zone main|z2 on|off
  heos_probe.py zvol main|z2 LEVEL          0-98; refuses above --max (default 60)
  heos_probe.py avr 'MV?'                   any raw command, prints the answer
  heos_probe.py avrlisten                   print status lines until Ctrl-C

Options: --host IP (skip discovery), --record FILE (append every line the
speaker sends, as JSON lines, for use as firmware test fixtures).
"""
import argparse
import json
import socket
import sys
import time
from urllib.parse import parse_qs, quote

SSDP_ADDR = ("239.255.255.250", 1900)
SSDP_ST = "urn:schemas-denon-com:device:ACT-Denon:1"
HEOS_PORT = 1255


def discover(timeout=3.0):
    """Return the IPs of HEOS speakers that answer an SSDP search."""
    msg = (
        "M-SEARCH * HTTP/1.1\r\n"
        f"HOST: {SSDP_ADDR[0]}:{SSDP_ADDR[1]}\r\n"
        'MAN: "ssdp:discover"\r\n'
        "MX: 2\r\n"
        f"ST: {SSDP_ST}\r\n\r\n"
    ).encode()
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 2)
    sock.settimeout(0.5)
    found = []
    try:
        for _ in range(2):  # UDP is lossy; ask twice
            sock.sendto(msg, SSDP_ADDR)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                data, (ip, _port) = sock.recvfrom(2048)
            except socket.timeout:
                continue
            if SSDP_ST.encode() in data and ip not in found:
                found.append(ip)
    finally:
        sock.close()
    return found


class HeosError(Exception):
    pass


class Heos:
    def __init__(self, host, record=None, timeout=5.0):
        self.sock = socket.create_connection((host, HEOS_PORT), timeout=timeout)
        self.buf = b""
        self.record = open(record, "a") if record else None

    def close(self):
        self.sock.close()
        if self.record:
            self.record.close()

    def read_line(self, timeout=5.0):
        """Next JSON message from the speaker (reply or event)."""
        self.sock.settimeout(timeout)
        while b"\r\n" not in self.buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise HeosError("speaker closed the connection")
            self.buf += chunk
        line, self.buf = self.buf.split(b"\r\n", 1)
        text = line.decode("utf-8")
        if self.record:
            self.record.write(text + "\n")
            self.record.flush()
        return json.loads(text)

    def command(self, cmd, **args):
        """Send one command, return (message_fields, payload, raw_reply)."""
        query = "&".join(f"{k}={quote(str(v), safe=',')}" for k, v in args.items())
        line = f"heos://{cmd}" + (f"?{query}" if query else "")
        self.sock.sendall(line.encode() + b"\r\n")
        while True:
            reply = self.read_line()
            heos = reply.get("heos", {})
            if heos.get("command") != cmd:
                continue  # an event, or a reply to something else
            message = heos.get("message", "")
            if message.startswith("command under process"):
                continue  # the real answer follows
            fields = {k: v[0] for k, v in parse_qs(message).items()}
            if heos.get("result") != "success":
                raise HeosError(f"{cmd} failed: {message}")
            return fields, reply.get("payload"), reply


AVR_PORT = 23
ZONES = {"main": ("ZM", "MV", "MU"), "z2": ("Z2", "Z2", "Z2MU")}


def avr_send(host, commands, wait=1.0, record=None):
    """Send raw control commands, return the status lines that come back."""
    sock = socket.create_connection((host, AVR_PORT), timeout=5)
    try:
        for c in commands:
            sock.sendall(c.encode("ascii") + b"\r")
            time.sleep(0.2)  # the receiver drops commands sent back to back
        sock.settimeout(wait)
        data = b""
        try:
            while True:
                chunk = sock.recv(4096)
                if not chunk:
                    break
                data += chunk
        except socket.timeout:
            pass
    finally:
        sock.close()
    lines = [l for l in data.decode("ascii", "replace").split("\r") if l]
    if record:
        with open(record, "a") as f:
            f.write(json.dumps({"avr_sent": commands, "avr_received": lines}) + "\n")
    return lines


def parse_zones(lines):
    """Turn status lines into {'main': {...}, 'z2': {...}}."""

    def level(digits):  # '42' -> 42.0, '425' -> 42.5
        return int(digits[:2]) + (0.5 if len(digits) == 3 else 0.0)

    z = {"main": {}, "z2": {}}
    for l in lines:
        if l in ("ZMON", "ZMOFF"):
            z["main"]["power"] = l[2:].lower()
        elif l in ("Z2ON", "Z2OFF"):
            z["z2"]["power"] = l[2:].lower()
        elif l.startswith("MVMAX"):
            z["main"]["max"] = level(l.split()[1])
        elif l.startswith("MV") and l[2:].isdigit():
            z["main"]["volume"] = level(l[2:])
        elif l in ("MUON", "MUOFF"):
            z["main"]["mute"] = l[2:].lower()
        elif l in ("Z2MUON", "Z2MUOFF"):
            z["z2"]["mute"] = l[4:].lower()
        elif l.startswith("Z2") and l[2:].isdigit():
            z["z2"]["volume"] = level(l[2:])
    return z


def cmd_zones(host, record):
    lines = avr_send(host, ["ZM?", "MV?", "MU?", "Z2?", "Z2MU?"], record=record)
    for name, s in parse_zones(lines).items():
        print(
            f"  {name:<5} power={s.get('power', '?'):<3}  "
            f"vol={s.get('volume', '?')}  mute={s.get('mute', '?')}"
            + (f"  max={s['max']}" if "max" in s else "")
        )


def show(obj):
    print(json.dumps(obj, indent=2, ensure_ascii=False))


def cmd_status(h):
    _, players, _ = h.command("player/get_players")
    _, groups, _ = h.command("group/get_groups")
    print("ROOMS")
    for p in players or []:
        pid = p["pid"]
        vol, _, _ = h.command("player/get_volume", pid=pid)
        mute, _, _ = h.command("player/get_mute", pid=pid)
        state, _, _ = h.command("player/get_play_state", pid=pid)
        grp = f"  gid={p['gid']}" if "gid" in p else ""
        print(
            f"  {p['name']:<24} pid={pid}  vol={vol.get('level'):>3}  "
            f"mute={mute.get('state'):<3}  {state.get('state')}{grp}"
        )
    print("GROUPS" if groups else "GROUPS  (none)")
    for g in groups or []:
        vol, _, _ = h.command("group/get_volume", gid=g["gid"])
        members = ", ".join(
            f"{m['name']} ({m['role']})" for m in g.get("players", [])
        )
        print(f"  {g['name']:<24} gid={g['gid']}  vol={vol.get('level'):>3}  {members}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", help="speaker IP; skips discovery")
    ap.add_argument("--record", help="append everything the speaker sends to this file")
    ap.add_argument("--max", type=int, default=60, help="highest level zvol will send (default 60)")
    ap.add_argument("action")
    ap.add_argument("args", nargs="*")
    a = ap.parse_args()

    if a.action == "discover":
        ips = discover()
        print("\n".join(ips) if ips else "No HEOS speakers answered.")
        return 0 if ips else 1

    host = a.host
    if not host:
        ips = discover()
        if not ips:
            print("No HEOS speakers answered. Try --host IP.", file=sys.stderr)
            return 1
        host = ips[0]
        print(f"# using speaker at {host}", file=sys.stderr)

    act, args = a.action, a.args
    if act in ("zones", "zone", "zvol", "avr", "avrlisten"):
        try:
            if act == "zones":
                cmd_zones(host, a.record)
            elif act == "zone":
                if args[0] not in ZONES or args[1] not in ("on", "off"):
                    ap.error("usage: zone main|z2 on|off")
                avr_send(host, [ZONES[args[0]][0] + args[1].upper()], record=a.record)
                time.sleep(1.0)  # power-up takes a moment to report
                cmd_zones(host, a.record)
            elif act == "zvol":
                lvl = int(args[1])
                if args[0] not in ZONES:
                    ap.error("usage: zvol main|z2 LEVEL")
                if not 0 <= lvl <= a.max:
                    ap.error(f"level must be 0-{a.max} (raise with --max)")
                avr_send(host, [f"{ZONES[args[0]][1]}{lvl:02d}"], record=a.record)
                cmd_zones(host, a.record)
            elif act == "avr":
                print("\n".join(avr_send(host, [args[0]], record=a.record)))
            else:
                print("# listening; change something on the receiver. Ctrl-C to stop.", file=sys.stderr)
                sock = socket.create_connection((host, AVR_PORT), timeout=5)
                sock.settimeout(None)
                try:
                    while True:
                        data = sock.recv(4096)
                        if not data:
                            break
                        print(data.decode("ascii", "replace").replace("\r", "\n"), end="", flush=True)
                finally:
                    sock.close()
        except (IndexError, ValueError):
            ap.error(f"{act}: bad or missing argument")
        except KeyboardInterrupt:
            pass
        return 0

    h = Heos(host, record=a.record)
    try:
        if act == "status":
            cmd_status(h)
        elif act == "vol":
            if len(args) == 2:
                h.command("player/set_volume", pid=args[0], level=args[1])
            show(h.command("player/get_volume", pid=args[0])[0])
        elif act == "gvol":
            if len(args) == 2:
                h.command("group/set_volume", gid=args[0], level=args[1])
            show(h.command("group/get_volume", gid=args[0])[0])
        elif act == "mute":
            if len(args) == 2:
                h.command("player/set_mute", pid=args[0], state=args[1])
            show(h.command("player/get_mute", pid=args[0])[0])
        elif act == "group":
            show(h.command("group/set_group", pid=args[0])[0])
        elif act == "state":
            if len(args) == 2:
                h.command("player/set_play_state", pid=args[0], state=args[1])
            show(h.command("player/get_play_state", pid=args[0])[0])
        elif act == "next":
            show(h.command("player/play_next", pid=args[0])[0])
        elif act == "raw":
            show(h.command(args[0])[2])
        elif act == "listen":
            h.command("system/register_for_change_events", enable="on")
            print("# listening; change something in the HEOS app. Ctrl-C to stop.", file=sys.stderr)
            while True:
                try:
                    show(h.read_line(timeout=60))
                except socket.timeout:
                    h.command("system/heart_beat")
        else:
            ap.error(f"unknown action {act!r}")
    except IndexError:
        ap.error(f"{a.action}: missing argument")
    except HeosError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        pass
    finally:
        h.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
