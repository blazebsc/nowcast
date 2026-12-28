# Nowcast

Shows what you're listening to on Discord.

Nowcast is a desktop app for Linux, Windows and macOS that tracks whatever
your media player is playing, cleans up the metadata, finds album art and
publishes a Discord Rich Presence. It lives in the tray, comes with a settings
window, and keeps its listening statistics on your own machine.

![Now Playing](docs/screenshot-nowplaying.png)

## What it does

### Platforms

| Platform | Media source | Release downloads |
|---|---|---|
| Linux | MPRIS over D-Bus | `.tar.gz`, `.deb`, `.rpm`, `.AppImage` |
| Windows 10/11 | SMTC (System Media Transport Controls, WinRT) | installer `.exe`, or portable `.zip` with Qt DLLs |
| macOS 11+ | MediaRemote (private framework, loaded at runtime) | `.dmg` |

Transport buttons (Previous, Play/Pause, Next) use the same native interface.
On Windows the media session is matched to the players database through
`win_winrt` / `win_smtc` app ids and executable names; on macOS through the
app's bundle identifier (`mac_mediaremote` / `mac_bundle`).

### Discord presence

- Watches every media player on the system, including players that start or
  stop while the app is running. Positions are extrapolated between updates
  and seeks are detected, also while paused. Property updates sent only as
  `invalidated` are re-read, and `playerctld` mirrors are ignored so the real
  player is always the one shown.
- Each running player instance is tracked separately (two browsers, two mpv
  windows), and known players resolve to their canonical id (`chromium` with
  identity Riff becomes player `riff`), so icons, enable switches and custom
  names follow the actual player.
- Publishes through the `ungive/discord-rpc` fork, so several Discord clients
  are covered at once. The activity uses Discord's LISTENING type.
- Shows the album cover from the music APIs and links it to the album or song
  page. A song link button and one custom button are optional.
- Display options: profile text (artist, song title, player name or "Music"),
  artist and album prefixes, single-line title and artist, the album line under
  the status (or player name or hidden), a small player logo badge on the cover
  whose hover text is the player name (the player's Discord large image is
  the fallback when a track has no cover), a progress bar from timestamps
  including the full range for paused media, and a timeout for paused media.
- Updates go through a sliding-window rate limiter
  (`presence_update_limiter_count` per `presence_update_limiter_time_frame`
  ms). The newest track state waits in a queue and is sent when allowed.
- Well-known players use their own Discord application ID, which is what makes
  the card say "Listening to Riff" instead of the default app name.
- Previous, Play/Pause and Next buttons in the Now Playing panel talk to the
  active player over MPRIS. The tray menu has the same three actions.

### Metadata edits

- Filters, repairs, recommended and optional replacements are read from the
  embedded preset JSON. Each rule carries its own regex, constants, example,
  player scope and platform scope.
- Settings store the original `disabled_edits` and `enabled_optional_edits`
  id lists.
- Custom regex edits can be added per attribute (title, artist, album, album
  artist).
- The Test edits box runs sample metadata through the active filters and
  edits and shows what would be shared.

### Players and artwork

- Player names, Discord application IDs and icons come from
  [`music-presence/media-players`](https://github.com/music-presence/media-players)
  (MIT). The v3 `experimental.lin_mpris_identity` matchers identify
  browser-hosted players such as VacuumTube, Cider, YouTube Music and ampcast
  by service name plus Identity or DesktopEntry.
- Browser tabs are matched by their `xesam:url` domain (`www.youtube.com` maps
  to YouTube, `music.youtube.com` to YouTube Music), so a Firefox or Chromium
  tab playing a video gets the site's Discord app, icon and badge. YouTube
  videos use the video thumbnail as cover art, and the cover click opens the
  video.
- Icons (`tray-menu` and `logo-128`) are downloaded, checked against their md5
  and cached in the config directory.
- Each player can be disabled or given a custom display name. The Players
  panel has a live search box.
- Covers and album links come from Deezer and iTunes at the chosen size
  (56, 200, 500 or 1000 px output). Spotify and TIDAL are optional and use
  client credentials you supply.
- Local `file://` covers are uploaded through the loon protocol when a proxy
  is configured. The client derives URLs with HMAC-SHA256, answers the
  server's upload requests and pins the bundled proxy certificate.

### The app

- Settings panels: Now Playing, Appearance, Discord, Players, Metadata,
  Services, Statistics, General, Advanced, Language, About.
- Light, dark and system themes, with eight accent colours and a custom colour
  picker.
- The Appearance preview is rendered by the same formatter as the real
  presence.
- Statistics: listening time for today, this week and all time, play counts,
  top artists and tracks, and a 14-day chart. Stored in `stats.json`, not
  uploaded.
- Local HTTP API on 127.0.0.1 with a port file: `/ping`, `/status`,
  `/_internal/show_on_launch` and `/_internal/open_settings`. Launching the
  app a second time opens the settings in the running instance.
- Tray icon with three states, the current track, transport actions, per
  player entries and a sharing toggle.
- 35 interface languages built from the MIT translations repository.
- Native media backends: MPRIS on Linux, SMTC on Windows, MediaRemote on macOS.
- News popups and a Check for updates button that asks GitHub for the newest
  Nowcast release, compares it with the running version and offers to open
  the release page when something newer exists.

## Screenshots

| Appearance | Statistics |
|---|---|
| ![Appearance](docs/screenshot-appearance.png) | ![Statistics](docs/screenshot-statistics.png) |

| Players | Metadata |
|---|---|
| ![Players](docs/screenshot-players.png) | ![Metadata](docs/screenshot-metadata.png) |

## Build and run

Requires Qt 6.4+ (Core, Gui, Widgets, Network, WebSockets; plus DBus on Linux),
CMake and a C++20 compiler. CI builds and tests every push on Ubuntu 24.04,
Windows (MSVC 2022) and macOS (arm64).
On Linux the packages are `qt6-base-dev qt6-websockets-dev libgl1-mesa-dev
cmake ninja-build g++`. On Windows use the official Qt 6.8+ MSVC build with
the Qt WebSockets module; on macOS any Qt 6.8+ install with WebSockets works.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure   # core tests + headless MPRIS e2e
./build/nowcast                              # sits in the tray, waits for media
```

The Linux end-to-end tests also need `dbus`, `python3`, `python3-dbus` and
`python3-gi`.

The discord-rpc fork, rapidjson and cpp-httplib live in `thirdparty/`.

### Test without a music player

```bash
python3 tools/fake_mpris_player.py            # fake MPRIS service
journalctl --user -f | grep nowcast           # logs (Qt logs go to journald)
./build/nowcast --screenshot-settings shot.png [panel]
./build/nowcast --version
```

Environment overrides for development and tests:

| Variable | Effect |
|---|---|
| `NOWCAST_CONFIG_DIR` | config directory instead of `~/.config/nowcast` |
| `NOWCAST_DISABLE_DISCORD` | do not connect to a real Discord client |
| `NOWCAST_PLAYERS_URL` | override the `players.json` URL, or `off` to skip fetching |

## Layout

| File | Responsibility |
|---|---|
| `src/main.cpp` | entry point, single-instance hand-off, screenshot and version modes |
| `src/application.h` | wires settings, observer, pipeline, presence, tray and API together |
| `src/system_media_observer.h` | MPRIS watching, position extrapolation, transport control |
| `src/mpris_id.h` | MPRIS bus-name preprocessing from the media-players spec |
| `src/pipeline.h`, `src/edits_engine.h` | metadata pipeline and preset JSON engine |
| `src/music_api.h` | Deezer, iTunes, Spotify and TIDAL APIs, OAuth2 |
| `src/loon_client.h` | loon cover-proxy client |
| `src/presence_format.h` | presence formatter and rate limiter, shared with the preview |
| `src/discord_presence.h` | Discord RPC consumer |
| `src/services.h` | players database and icons, news, update check |
| `src/settings.h` | JSON settings |
| `src/stats.h` | local listening statistics |
| `src/theme.h`, `src/ui_widgets.h` | theme stylesheet, toggle switch, small helpers |
| `src/settings_window.h` | the settings UI |
| `src/tray.h`, `src/local_api.h`, `src/i18n.h`, `src/brand.h` | tray, HTTP API, translations, product identity |

## Tests

- `tests/test_core.cpp` covers preset edits, settings round-trip and
  migration, presence formatting and the rate limiter, the players database
  and icon download, pipeline staleness, the loon protocol against a mock
  WebSocket server, and listening statistics.
- `tests/e2e_mpris.sh` starts a headless app and a fake MPRIS player, checks
  that a preset edit reaches `/status`, and confirms single-instance
  hand-off.
- `tests/e2e_identity.sh` checks the identity-qualified player lookup against
  a fixture.

## Legal and credits

Nowcast is released under the [MIT licence](LICENSE). It is not affiliated
with Music Presence, Discord, or any music service named in the app.

- Player identifiers and icons: `music-presence/media-players` (MIT)
- Interface translations: `music-presence/translations` (MIT)
- Discord RPC: `ungive/discord-rpc` fork (MIT), rapidjson (MIT)
- Local HTTP server: cpp-httplib (MIT)
- Application framework: Qt 6 (LGPLv3)

The embedded filter presets, translations and player database are
configuration data from permissively licensed sources or interoperability
research, not code from Music Presence.
