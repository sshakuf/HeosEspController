#!/usr/bin/env python3
"""Link a Spotify account and try the Spotify calls the remote will make.

Standard library only. Settings live in the project's .env:

  SPOTIFY_CLIENT_ID=...        from your app at developer.spotify.com/dashboard
  SPOTIFY_CLIENT_SECRET=...
  SPOTIFY_REFRESH_TOKEN=...    written by `login`

  spotify_probe.py login                 one-time browser login; saves the refresh token to .env
  spotify_probe.py devices               Spotify Connect devices your account can see right now
  spotify_probe.py playlists             your playlists, numbered
  spotify_probe.py status                what is playing and where
  spotify_probe.py play N [DEVICE]       play playlist number N (from `playlists`) on a device
                                         (name or part of it; default: the receiver if visible)

The app's Redirect URI in the Spotify dashboard must be exactly:
  http://127.0.0.1:8888/callback
"""
import base64
import http.server
import json
import os
import secrets
import ssl
import sys
import urllib.error
import urllib.parse
import urllib.request
import webbrowser

REDIRECT_URI = "http://127.0.0.1:8888/callback"
SCOPES = "user-read-playback-state user-modify-playback-state playlist-read-private playlist-read-collaborative"
ENV_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), ".env")
API = "https://api.spotify.com/v1"


def tls_context():
    """Certificate checking that also works on Pythons shipped without a CA
    bundle (PlatformIO's is one): fall back to certifi or the system bundle."""
    ctx = ssl.create_default_context()
    if ctx.cert_store_stats()["x509_ca"] == 0:
        try:
            import certifi
            ctx.load_verify_locations(certifi.where())
        except ImportError:
            for path in ("/etc/ssl/cert.pem", "/etc/ssl/certs/ca-certificates.crt"):
                if os.path.exists(path):
                    ctx.load_verify_locations(path)
                    break
    return ctx


TLS = tls_context()


def read_env():
    values = {}
    try:
        with open(ENV_PATH, encoding="utf-8-sig") as f:
            for line in f:
                line = line.strip()
                if line and not line.startswith("#") and "=" in line:
                    k, v = line.split("=", 1)
                    values[k.strip()] = v.strip().strip('"')
    except FileNotFoundError:
        pass
    return values


def save_env_value(key, value):
    """Set KEY=value in .env, replacing an existing line or appending one."""
    try:
        with open(ENV_PATH, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except FileNotFoundError:
        lines = []
    for i, line in enumerate(lines):
        if line.split("=", 1)[0].strip() == key:
            lines[i] = f"{key}={value}"
            break
    else:
        lines.append(f"{key}={value}")
    with open(ENV_PATH, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


def need(env, *keys):
    missing = [k for k in keys if not env.get(k)]
    if missing:
        sys.exit("Missing in .env: " + ", ".join(missing) + "\nSee the top of this file (or run with -h).")


def token_request(env, fields):
    basic = base64.b64encode(f"{env['SPOTIFY_CLIENT_ID']}:{env['SPOTIFY_CLIENT_SECRET']}".encode()).decode()
    req = urllib.request.Request(
        "https://accounts.spotify.com/api/token",
        data=urllib.parse.urlencode(fields).encode(),
        headers={"Authorization": "Basic " + basic, "Content-Type": "application/x-www-form-urlencoded"},
    )
    try:
        with urllib.request.urlopen(req, timeout=15, context=TLS) as r:
            return json.load(r)
    except urllib.error.HTTPError as e:
        sys.exit(f"Spotify refused the token request ({e.code}): {e.read().decode(errors='replace')}")


def access_token(env):
    need(env, "SPOTIFY_CLIENT_ID", "SPOTIFY_CLIENT_SECRET", "SPOTIFY_REFRESH_TOKEN")
    reply = token_request(env, {"grant_type": "refresh_token", "refresh_token": env["SPOTIFY_REFRESH_TOKEN"]})
    if reply.get("refresh_token"):  # Spotify may rotate it; keep .env current
        save_env_value("SPOTIFY_REFRESH_TOKEN", reply["refresh_token"])
    return reply["access_token"]


def api(token, method, path, body=None):
    """Returns (status, parsed JSON or None)."""
    req = urllib.request.Request(
        API + path,
        method=method,
        data=json.dumps(body).encode() if body is not None else None,
        headers={"Authorization": "Bearer " + token, "Content-Type": "application/json"},
    )
    try:
        with urllib.request.urlopen(req, timeout=15, context=TLS) as r:
            raw = r.read()
            return r.status, (json.loads(raw) if raw.strip() else None)
    except urllib.error.HTTPError as e:
        raw = e.read().decode(errors="replace")
        try:
            return e.code, json.loads(raw)
        except ValueError:
            return e.code, {"error": {"message": raw}}


def login(env):
    need(env, "SPOTIFY_CLIENT_ID", "SPOTIFY_CLIENT_SECRET")
    state = secrets.token_urlsafe(16)
    result = {}

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            q = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
            if q.get("state", [""])[0] != state:
                self.send_error(400, "state mismatch")
                return
            result["code"] = q.get("code", [""])[0]
            result["error"] = q.get("error", [""])[0]
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.end_headers()
            self.wfile.write(b"<h2>Done. You can close this tab and go back to the terminal.</h2>")

        def log_message(self, *args):
            pass

    url = "https://accounts.spotify.com/authorize?" + urllib.parse.urlencode(
        {"client_id": env["SPOTIFY_CLIENT_ID"], "response_type": "code", "redirect_uri": REDIRECT_URI,
         "scope": SCOPES, "state": state}
    )
    server = http.server.HTTPServer(("127.0.0.1", 8888), Handler)
    print("Opening your browser to log in to Spotify. If it does not open, visit:\n" + url)
    webbrowser.open(url)
    while "code" not in result:
        server.handle_request()
    server.server_close()
    if not result["code"]:
        sys.exit("Login was not approved: " + (result["error"] or "no code returned"))

    reply = token_request(env, {"grant_type": "authorization_code", "code": result["code"],
                                "redirect_uri": REDIRECT_URI})
    save_env_value("SPOTIFY_REFRESH_TOKEN", reply["refresh_token"])
    print("Linked. The refresh token is saved in .env (SPOTIFY_REFRESH_TOKEN).")


def all_playlists(token):
    items, path = [], "/me/playlists?limit=50"
    while path:
        status, data = api(token, "GET", path)
        if status != 200:
            sys.exit(f"Could not list playlists ({status}): {data}")
        items += [p for p in data["items"] if p]
        nxt = data.get("next")
        path = nxt[len(API):] if nxt else None
    return items


def devices(token):
    status, data = api(token, "GET", "/me/player/devices")
    if status != 200:
        sys.exit(f"Could not list devices ({status}): {data}")
    return data["devices"]


def main():
    args = sys.argv[1:]
    if not args or args[0] in ("-h", "--help"):
        print(__doc__)
        return 0
    env = read_env()
    action = args[0].rstrip(".,")  # forgive a pasted trailing full stop
    if action not in ("login", "devices", "playlists", "status", "play"):
        sys.exit(f"Unknown action '{args[0]}'. Run with -h.")

    if action == "login":
        login(env)
        return 0

    token = access_token(env)
    if action == "devices":
        found = devices(token)
        if not found:
            print("Spotify sees no devices right now.")
        for d in found:
            print(f"  {d['name']:<28} {d['type']:<10} {'ACTIVE' if d['is_active'] else '':<7} id={d['id']}")
    elif action == "playlists":
        for i, p in enumerate(all_playlists(token), 1):
            # Spotify renamed the playlist's "tracks" field to "items"; accept either.
            total = (p.get("items") or p.get("tracks") or {}).get("total", "?")
            print(f"  {i:>3}  {p['name']}  ({total} tracks)")
    elif action == "status":
        status, data = api(token, "GET", "/me/player")
        if status == 204 or not data:
            print("Nothing is playing.")
        else:
            item = data.get("item") or {}
            artists = ", ".join(a["name"] for a in item.get("artists", []))
            print(f"  {'playing' if data.get('is_playing') else 'paused'} on {data['device']['name']}: "
                  f"{item.get('name', '?')} — {artists}")
            print(f"  context: {(data.get('context') or {}).get('uri', 'none')}")
    elif action == "play":
        if len(args) < 2 or not args[1].isdigit():
            sys.exit("usage: play N [DEVICE]   (N from `playlists`)")
        lists = all_playlists(token)
        n = int(args[1])
        if not 1 <= n <= len(lists):
            sys.exit(f"No playlist number {n}; you have {len(lists)}.")
        wanted = " ".join(args[2:]).lower() or "marantz"
        found = devices(token)
        match = [d for d in found if wanted in d["name"].lower()]
        if not match:
            names = ", ".join(d["name"] for d in found) or "none"
            sys.exit(f"No device matching '{wanted}'. Spotify currently sees: {names}")
        status, data = api(token, "PUT", "/me/player/play?device_id=" + urllib.parse.quote(match[0]["id"]),
                           {"context_uri": lists[n - 1]["uri"]})
        if status in (200, 202, 204):
            print(f"Playing '{lists[n - 1]['name']}' on {match[0]['name']}.")
        else:
            sys.exit(f"Spotify refused ({status}): {data}")
    else:
        sys.exit(f"Unknown action '{action}'. Run with -h.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
