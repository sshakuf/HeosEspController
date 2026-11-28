# Receiver remote

A round touch remote for a Marantz/Denon receiver with two zones, running on the
Waveshare ESP32-S3-Touch-AMOLED-1.75. It finds the receiver on the Wi-Fi by
itself and talks to it directly: no server, no phone app, no accounts.

- Left half of the screen is the Main zone, right half is Zone 2.
- Tap the middle of a half to turn that zone on or off.
- Drag along a half's arc at the screen edge to set that zone's volume.
  A zone that is off is never sent a volume command.
- Centre button: play/pause, with next track above it. The song title scrolls underneath.
- Green button: your Spotify playlists, most recently played first. Tap one to play it on the receiver.
- Battery level is shown at the top when a battery is connected. On battery the remote
  sleeps after a minute without touch; touch the screen (or press BOOT) to wake it.
  It takes a few seconds to reconnect. Plugged in, it stays connected and only blanks the screen.
- The PWR button (or BOOT) closes the screen and opens it again. On battery, closing puts the
  remote to sleep; touch the screen or press BOOT to wake it (the PWR button cannot wake it from sleep).

## Setup

Everything is configured in one file, `.env`, in the project folder. The build reads it
and bakes the values into the firmware, so after changing anything in `.env` you flash
again. `.env` is git-ignored: it holds your passwords and is never committed.

### 1. What you need

- The Waveshare ESP32-S3-Touch-AMOLED-1.75 board and a USB-C data cable.
- [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/) (`pio` on the command line).
  The first build downloads the ESP32 toolchain and libraries, which takes a few minutes.
- Python 3 for the Mac tools (the one that ships with PlatformIO works).
- A Marantz or Denon receiver with HEOS built in, on the same network as the remote.

### 2. Wi-Fi

```
cp .env.example .env
```

Edit `.env`:

```
WIFI_SSID=your network name
WIFI_PASSWORD=your network password
```

- The network must be 2.4 GHz; the board cannot join a 5 GHz-only network.
- Write the values as they are. `#` and spaces inside a value are fine. Only wrap a value in
  double quotes if it begins or ends with a space.
- There is no on-device Wi-Fi setup and no phone pairing: to change network, edit `.env` and flash again.

### 3. The receiver (HEOS and zones)

Nothing about the receiver goes in `.env`. The remote finds it on the network by itself,
remembers its address, and uses two of its built-in services:

- the receiver's control port, for zone power, volume and input source;
- HEOS, for play/pause, next track and the song title.

On the receiver itself, check these once:

- **Network control must stay on in standby**, otherwise the remote cannot turn a zone on
  from standby. In the receiver's setup menu: Network → Network Control → Always On.
- **Zone 2 must be set up** (speakers or pre-out assigned) if you want to use the right half.
- Give the receiver a fixed address in your router if you can. The remote copes with a
  changed address by searching again, but that takes longer.

Optional settings in `.env`:

```
VOLUME_CAP=60        # the remote never sends a volume above this (1-98)
ZONE1_NAME=Main      # label on the left half
ZONE2_NAME=Zone 2    # label on the right half
```

Turning Main on from the remote also switches Main to the HEOS input.

You can try the receiver from the computer before flashing anything:

```
python3 tools/heos_probe.py zones     # power, volume and mute of both zones
python3 tools/remote.py               # a menu remote in the terminal
```

### 4. Flash

Plug the board in over USB and run:

```
pio run -t upload
```

The screen shows "Connecting to <your network>", then "Looking for receiver", then the
two zones. If it stays on the first screen, the Wi-Fi name or password in `.env` is wrong
(or the network is 5 GHz only).

### 5. Spotify (optional)

The green button lists your playlists and plays one on the receiver. It needs Spotify
Premium and a one-time link, done on the computer:

1. Go to https://developer.spotify.com/dashboard, log in and create an app.
   - Redirect URI: exactly `http://127.0.0.1:8888/callback`
   - APIs used: tick **Web API**
2. Open the app's settings and copy the Client ID and Client secret into `.env`:

   ```
   SPOTIFY_CLIENT_ID=...
   SPOTIFY_CLIENT_SECRET=...
   ```
3. Link your account:

   ```
   python3 tools/spotify_probe.py login
   ```

   Your browser opens; log in and approve. The tool writes `SPOTIFY_REFRESH_TOKEN` into `.env`.
4. Check it from the computer (optional but quick):

   ```
   python3 tools/spotify_probe.py devices     # the receiver should be listed
   python3 tools/spotify_probe.py playlists
   python3 tools/spotify_probe.py play 1
   ```
5. Flash again (`pio run -t upload`) so the firmware has the Spotify settings.

Notes:

- Spotify only lists the receiver while the receiver is on the network; if the remote says
  "Spotify cannot see the receiver right now", start anything on the receiver once from the
  Spotify app and try again.
- If Spotify shows the receiver under an unusual name, or you want a different device, set
  `SPOTIFY_DEVICE_NAME` in `.env` to part of the name shown by `devices`.
- The playlist list is saved on the remote and refreshed in the background, so a playlist
  you just created can take up to a minute to appear.
- If you run `login` again, flash again afterwards.

### 6. Updating over Wi-Fi (optional)

Set a password in `.env` and flash once over USB:

```
OTA_PASSWORD=choose-something
```

After that, with the remote awake and on the same network:

```
pio run -e ota -t upload
```

The screen shows the progress and the remote restarts into the new firmware. A remote
that is asleep on battery cannot be updated: wake it or plug it in first. If the upload
stops with "Address already in use", run it again. Leave `OTA_PASSWORD` empty to switch
Wi-Fi updates off.

### If something is wrong

| What you see | What it means |
|---|---|
| Stuck on "Connecting to …" | Wrong Wi-Fi name or password in `.env`, or a 5 GHz-only network. It retries by itself every 10 seconds. |
| Stuck on "Looking for receiver" | The receiver is off the network, or on a different network or VLAN from the remote. |
| "receiver not answering - restart it" in red | The receiver accepts the connection but its control service has hung. Play/pause still work. Unplug the receiver for 30 seconds. |
| A zone shows `--` | The receiver has not reported that zone yet. |
| Volume stops at 60 | That is `VOLUME_CAP`. |
| Spotify page says it is not set up | The Spotify values are missing from `.env`, or the firmware was not flashed after adding them. |

`pio device monitor` shows what the remote is doing.

## Commands

| Command | What it does |
|---|---|
| `pio run -t upload` | Build and flash the remote |
| `pio run -e ota -t upload` | Build and update over Wi-Fi |
| `pio device monitor` | Serial log and debug console (keys below) |
| `pio run -e bringup -t upload` | Flash a display/touch test screen only |
| `pio test -e native` | Run the protocol, model and geometry tests on the computer |
| `python3 -m unittest scripts/test_load_env.py` | Test the `.env` loader |

Debug console keys in the serial monitor: `1`/`2` toggle Main/Zone 2, `u`/`j`
Main louder/quieter, `i`/`k` Zone 2 louder/quieter, `p` play/pause, `>` next track,
`s` print state, `b` battery and power, `l` reload Spotify playlists, `y` play the first
playlist, `z` sleep now.

## Mac tools

These talk to the receiver from the computer, with the same rules as the remote:

- `python3 tools/remote.py` — interactive menu remote.
- `python3 tools/heos_probe.py zones` (and `status`, `listen`, `avrlisten`, ...) —
  one-shot commands for exploring the two protocols. Run it with `-h` for the list.
- `python3 tools/spotify_probe.py` — Spotify login and test calls (see Setup).

## How it is put together

- `lib/core/` — plain C++ with no Arduino dependency, tested on the computer:
  the receiver's control protocol (TCP 23), the HEOS protocol (TCP 1255), the
  state model with the volume rules, and the touch geometry.
- `src/board.*` — display, touch and LVGL glue; the only place with pin numbers.
- `src/receiver.*` — a background task that discovers the receiver (SSDP),
  keeps both connections alive and owns the state.
- `src/spotify.*` — a background task for the Spotify Web API; `lib/core/spotify_protocol.*`
  holds its parsing and the recently-played ordering.
- `src/ota.*`, `src/net.*` — updates over Wi-Fi, and the Wi-Fi connection with retries.
- `src/ui*.cpp` — the LVGL screens.
- `scripts/load_env.py` — turns `.env` into `include/env_config.h` before each build.

Design and plan: `docs/superpowers/specs/` and `docs/superpowers/plans/`.

Built on Arduino core 3.3.11 through the pioarduino platform (pinned in
`platformio.ini`); core 4.x does not build the display library used here.
