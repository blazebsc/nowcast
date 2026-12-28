# Nowcast

**Broadcast what you're listening to on Discord.**

Nowcast is a Linux desktop app that shows the track you're playing in your Discord
status. It watches any MPRIS media player, cleans up messy metadata with
configurable presets, finds album art through public music APIs and publishes a
customizable Discord Rich Presence — with a modern settings UI, per-player
branding, a live preview, transport controls and local listening statistics.

![Now Playing](docs/screenshot-nowplaying.png)

## Features

**Presence**
- Detects every MPRIS player on the session bus (connect/disconnect watching,
  live position extrapolation, seek detection), preprocessed per the
  [media-players spec](https://github.com/music-presence/media-players)
- Discord Rich Presence via the `ungive/discord-rpc` fork (multi-client):
  LISTENING activity, album cover, clickable cover linking to the album/song,
  configurable profile display text (artist / song title / player name / music),
  artist & album line prefixes, single-line title, the line under the status
  (player name by default, or album name / hidden), progress-bar timestamps
  (frozen when paused), song link + custom buttons, paused-media duration limit
- Presence update rate limiter (`presence_update_limiter_count` per
  `presence_update_limiter_time_frame` ms, sliding window; latest state queued
  and flushed when allowed)
- Per-player Discord application IDs so Discord shows "Listening to Riff",
  "Listening to Spotify", etc. (from the players database)
- Transport controls (Previous / Play-Pause / Next) in the Now Playing panel
  and tray menu

**Metadata pipeline**
- Data-driven filter/repair/replacement engine over the embedded preset JSON:
  raw filters, repair replacements, recommended and optional replacements,
  regex constants, examples, per-player and per-platform scoping. Settings use
  `disabled_edits` / `enabled_optional_edits` id lists
- Custom user regex edits per attribute (title/artist/album/album artist)
- "Test edits" box in the Metadata panel to try rules against sample metadata

**Players**
- Well-known player database from
  [`music-presence/media-players`](https://github.com/music-presence/media-players)
  (MIT): display names, per-player Discord app IDs, and v3
  `experimental.lin_mpris_identity` matchers (service + Identity/DesktopEntry)
  for browser-hosted players (VacuumTube, Cider, YouTube Music, ampcast, …),
  with qualified matchers taking priority over plain identifiers
- Player icons (`tray-menu` / `logo-128`) downloaded, md5-verified and cached;
  shown in the tray menu and the Players panel
- Per-player settings: enable/disable and display-as name; live player search

**Cover art**
- Album covers and song links from Deezer and iTunes (preferred size honored:
  56/200 → 250/500/1000), optional Spotify and TIDAL APIs with your own
  client credentials (client-credentials OAuth flow), and an independent
  implementation of the loon cover-proxy protocol (server-driven uploads,
  HMAC URL derivation, pinned proxy CA) for local `file://` covers

**App**
- Settings UI with a branded sidebar: Now Playing, Appearance, Discord,
  Players, Metadata, Services, Statistics, General, Advanced, Language, About
- Light / dark / system themes plus configurable accent colour
- Live Discord-card preview using the same formatter as the real presence
- Local listening statistics (today / week / all time, plays, top artists and
  tracks, 14-day chart) stored only on your machine in `stats.json`
- Local HTTP API (`/ping`, `/status`, `/_internal/show_on_launch`,
  `/_internal/open_settings`) on 127.0.0.1 with port file, used for
  single-instance hand-off and status reporting
- Tray icon (3 states), now-playing line, transport controls, per-player
  menu with icons, sharing toggle
- 35 languages compiled from the MIT translations repository
- News popups and an informational update check against the upstream release

## Screenshots

| Appearance | Statistics |
|---|---|
| ![Appearance](docs/screenshot-appearance.png) | ![Statistics](docs/screenshot-statistics.png) |

| Players | Metadata |
|---|---|
| ![Players](docs/screenshot-players.png) | ![Metadata](docs/screenshot-metadata.png) |

## Build & run

Requires Qt 6 (Core, Gui, Widgets, DBus, Network, WebSockets), CMake and a
C++20 compiler. CMake and ninja/make are the only build tools.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure   # core + headless MPRIS e2e tests
./build/nowcast                              # sits in the tray, waits for media
```

The discord-rpc fork, rapidjson and cpp-httplib are vendored in `thirdparty/`.

### Test without a music player

```bash
python3 tools/fake_mpris_player.py            # fake MPRIS service
journalctl --user -f | grep nowcast           # logs (Qt logs go to journald)
./build/nowcast --screenshot-settings shot.png [panel]
./build/nowcast --version
```

Environment overrides for development/tests:

| Variable | Effect |
|---|---|
| `NOWCAST_CONFIG_DIR` | override the config directory |
| `NOWCAST_DISABLE_DISCORD` | do not connect to a real Discord client |
| `NOWCAST_PLAYERS_URL` | override `players.json` URL, or `off` to disable fetching |

The local API keeps the original's single-instance behaviour: launching a
second time opens the settings in the running app and exits.

## Layout

| File | Responsibility |
|---|---|
| `src/main.cpp` | entry point, single-instance hand-off, screenshot/version modes |
| `src/application.h` | top-level wiring: settings, observer, pipeline, presence, tray, API |
| `src/system_media_observer.h` | MPRIS watching, position extrapolation, transport control |
| `src/mpris_id.h` | MPRIS bus-name preprocessing (media-players spec) |
| `src/pipeline.h`, `src/edits_engine.h` | metadata pipeline + preset JSON engine |
| `src/music_api.h` | Deezer, iTunes, Spotify, TIDAL APIs + OAuth2 |
| `src/loon_client.h` | loon cover-proxy protocol client |
| `src/presence_format.h` | presence formatter + rate limiter (shared with preview) |
| `src/discord_presence.h` | Discord RPC consumer |
| `src/services.h` | players database + icons, news, update check |
| `src/settings.h` | JSON settings (original key names + Nowcast appearance keys) |
| `src/stats.h` | local listening statistics |
| `src/theme.h`, `src/ui_widgets.h` | themes/accent stylesheet, small widgets |
| `src/settings_window.h` | the settings UI |
| `src/tray.h`, `src/local_api.h`, `src/i18n.h`, `src/brand.h` | tray, HTTP API, translations, product identity |

## Tests

- `tests/test_core.cpp` — preset edits from the embedded JSON, settings
  round-trip + migration, presence formatting + rate limiter, players database
  + icon download/md5, pipeline staleness, loon protocol against a mock
  WebSocket server, local listening statistics
- `tests/e2e_mpris.sh` — headless app + fake MPRIS player: local API status,
  preset edit applied, single-instance hand-off
- `tests/e2e_identity.sh` — identity-qualified player lookup from a fixture

## Legal & credits

Nowcast is an independent project released under the [MIT licence](LICENSE).
It is not affiliated with Music Presence, Discord, or any music service named
in the app.

- Player identifiers and icons: [`music-presence/media-players`](https://github.com/music-presence/media-players) (MIT)
- Interface translations: `music-presence/translations` (MIT)
- Discord RPC: `ungive/discord-rpc` fork (MIT), rapidjson (MIT)
- Local HTTP server: cpp-httplib (MIT)
- Application framework: Qt 6 (LGPLv3)

Nowcast contains no code from Music Presence. Its embedded filter presets,
translations and player database are configuration data from permissively
licensed sources or interoperability research.
