"""PlatformIO pre-build step: turn .env into include/env_config.h.

Also importable on its own (see test_load_env.py).
"""
import os
import sys

REQUIRED = ("WIFI_SSID", "WIFI_PASSWORD")
DEFAULTS = {
    "VOLUME_CAP": "60",
    "ZONE1_NAME": "Main",
    "ZONE2_NAME": "Zone 2",
    # Spotify is optional: empty means the Spotify page says it is not set up.
    "SPOTIFY_CLIENT_ID": "",
    "SPOTIFY_CLIENT_SECRET": "",
    "SPOTIFY_REFRESH_TOKEN": "",
    "SPOTIFY_DEVICE_NAME": "",
    # Empty means updates over Wi-Fi are switched off.
    "OTA_PASSWORD": "",
}
STRING_KEYS = (
    "WIFI_SSID",
    "WIFI_PASSWORD",
    "ZONE1_NAME",
    "ZONE2_NAME",
    "SPOTIFY_CLIENT_ID",
    "SPOTIFY_CLIENT_SECRET",
    "SPOTIFY_REFRESH_TOKEN",
    "SPOTIFY_DEVICE_NAME",
    "OTA_PASSWORD",
)


def parse_env(text):
    """KEY=value lines. '#' is a comment only at the start of a line."""
    values = {}
    for line in text.lstrip("\ufeff").splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        value = value.strip()
        if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
            value = value[1:-1]
        values[key.strip()] = value
    return values


def c_string(value):
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def render_header(values):
    missing = [k for k in REQUIRED if not values.get(k)]
    if missing:
        sys.exit(".env is missing " + ", ".join(missing))
    merged = {**DEFAULTS, **{k: v for k, v in values.items() if v != ""}}
    cap = merged["VOLUME_CAP"]
    if not cap.isdigit() or not 1 <= int(cap) <= 98:
        sys.exit("VOLUME_CAP in .env must be a whole number from 1 to 98")
    lines = ["// Generated from .env by scripts/load_env.py. Do not edit.", "#pragma once"]
    lines += [f"#define {k} {c_string(merged[k])}" for k in STRING_KEYS]
    lines.append(f"#define VOLUME_CAP {int(cap)}")
    return "\n".join(lines) + "\n"


def generate(project_dir):
    env_path = os.path.join(project_dir, ".env")
    if not os.path.exists(env_path):
        sys.exit("Create .env from .env.example (WIFI_SSID, WIFI_PASSWORD)")
    with open(env_path, encoding="utf-8") as f:
        values = parse_env(f.read())
    header = render_header(values)
    out_path = os.path.join(project_dir, "include", "env_config.h")
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    try:
        with open(out_path, encoding="utf-8") as f:
            if f.read() == header:
                return values  # unchanged: do not trigger a rebuild
    except FileNotFoundError:
        pass
    with open(out_path, "w", encoding="utf-8") as f:
        f.write(header)
    return values


try:
    Import("env")  # noqa: F821  (provided by PlatformIO/SCons)
except NameError:
    pass
else:
    settings = generate(env.subst("$PROJECT_DIR"))  # noqa: F821
    # Uploading over Wi-Fi (pio run -e ota -t upload) needs the same password the firmware has.
    if env.subst("$UPLOAD_PROTOCOL") == "espota":  # noqa: F821
        if not settings.get("OTA_PASSWORD"):
            sys.exit("Set OTA_PASSWORD in .env (and flash once over USB) before updating over Wi-Fi")
        env.Append(UPLOAD_FLAGS=["--auth=" + settings["OTA_PASSWORD"]])  # noqa: F821
