// Core self-checks for the rebuild (run via ctest or directly).
// Plain asserts, no test framework, one binary.
#include "settings.h"
#include "edits_engine.h"
#include "presence_format.h"
#include "services.h"
#include "loon_client.h"
#include "pipeline.h"
#include "mpris_id.h"
#include "stats.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QWebSocket>
#include <QWebSocketServer>
#include <cstdio>

Q_LOGGING_CATEGORY(logApp, "application")
Q_LOGGING_CATEGORY(logNews, "news")
Q_LOGGING_CATEGORY(logApi, "api.music")
Q_LOGGING_CATEGORY(logPresence, "presence.discord")
Q_LOGGING_CATEGORY(logLoon, "api.loon")
Q_LOGGING_CATEGORY(logMedia, "media.mpris")

static int g_failed = 0;

static bool wait_until(const std::function<bool()>& cond, int timeout_ms = 4000);

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failed;                                                          \
        }                                                                        \
    } while (0)

#define CHECK_STR(actual, expected)                                              \
    do {                                                                         \
        const QString _a = (actual);                                             \
        const QString _e = (expected);                                           \
        if (_a != _e) {                                                          \
            std::fprintf(stderr, "FAIL %s:%d: %s == %s\n  got:  %s\n  want: %s\n", \
                         __FILE__, __LINE__, #actual, #expected,                 \
                         _a.toUtf8().constData(), _e.toUtf8().constData());      \
            ++g_failed;                                                          \
        }                                                                        \
    } while (0)

struct TempRoot {
    QTemporaryDir dir;
    int counter = 0;
    QString subdir(const char* name) {
        const QString d = dir.path() + "/" + name + "_" + QString::number(++counter);
        QDir(d).removeRecursively();
        QDir().mkpath(d);
        return d;
    }
};

static QString make_config(TempRoot& root, const char* name) {
    const QString d = root.subdir(name);
    qputenv("NOWCAST_CONFIG_DIR", d.toUtf8());
    qputenv("NOWCAST_PLAYERS_URL", "off");   // keep unit tests offline
    return d;
}

// ---------------------------------------------------------------- edits ----

static media::Media media_from_example(const QJsonObject& ex) {
    media::Media m;
    m.title = ex.value("title").toString();
    m.artist = ex.value("artist").toString();
    m.album = ex.value("album").toString();
    m.album_artist = ex.value("album_artist").toString();
    return m;
}

static const edits::Edit* find_edit(const edits::PresetCatalog& c, const QString& id) {
    for (const auto& e : c.edits())
        if (e.id == id) return &e;
    return nullptr;
}

static void test_edits(TempRoot& root) {
    make_config(root, "edits");
    const edits::PresetCatalog catalog = edits::PresetCatalog::embedded();
    CHECK(catalog.edits().size() == 11);   // 5 filters, 4 repairs, 2 recommended, 0 optional

    settings::SettingsManager s;

    // Every raw filter example must be filtered when enabled, and not when disabled.
    int filter_count = 0;
    for (const edits::Edit& e : catalog.edits()) {
        if (e.kind != edits::Kind::RawFilter) continue;
        ++filter_count;
        const QString platform = e.platform.isEmpty() ? edits::platform_name() : e.platform;
        media::Media example = media_from_example(e.example);
        if (e.example.isEmpty()) {
            // two ad filters ship without an example object; synthesize one
            if (e.id == "spotify-filter-advertisements") example.title = "Advertisement";
            else if (e.id == "deezer-filter-advertisements") example.title = "-Advertisement deezer";
            else CHECK(!e.example.isEmpty());
        }
        CHECK(catalog.is_filtered(example, e.player, s, platform));
        s.set_edit_enabled(e.id, false, true);
        CHECK(!catalog.is_filtered(example, e.player, s, platform));
        s.set_edit_enabled(e.id, true, true);
        // wrong player must not trigger the filter
        CHECK(!catalog.is_filtered(example, "unrelated-player", s, platform));
    }
    CHECK(filter_count == 5);

    // Non-matching metadata must pass all filters.
    media::Media benign;
    benign.title = "Dance Monkey";
    benign.artist = "Tones And I";
    benign.album = "Dance Monkey - Single";
    CHECK(!catalog.is_filtered(benign, "apple-music", s));
    CHECK(!catalog.is_filtered(benign, "spotify", s));
    // Spotify ad: title without album
    media::Media spotify_ad = benign;
    spotify_ad.album.clear();
    CHECK(catalog.is_filtered(spotify_ad, "spotify", s));
    CHECK(!catalog.is_filtered(spotify_ad, "apple-music", s));
    // Deezer ad pattern (case-insensitive)
    media::Media deezer_ad;
    deezer_ad.title = "-Something deezer";
    CHECK(catalog.is_filtered(deezer_ad, "deezer", s));
    // Multi-language station regex from the preset constants
    media::Media jp_station;
    jp_station.title = QString::fromUtf8("太郎さんのステーション");
    CHECK(catalog.is_filtered(jp_station, "apple-music", s));

    // Repair replacements: expected outputs derived from the preset regexes.
    auto apply_repair = [&](const QString& id, const QString& player, const QString& platform,
                            media::Media m) {
        const edits::Edit* e = find_edit(catalog, id);
        CHECK(e != nullptr);
        if (!e) return m;
        const QString p = platform.isEmpty() ? edits::platform_name() : platform;
        catalog.transform(m, player, s, p);
        return m;
    };
    {
        const edits::Edit* e = find_edit(catalog, "apple-music-remove-personal-station-from-artist");
        media::Media m = media_from_example(e->example);
        // fixed platform: the Windows-only split repair must not run here
        m = apply_repair(e->id, "apple-music", "linux", m);
        CHECK_STR(m.artist, QString::fromUtf8("Bon Jovi — Crush"));
    }
    {
        const edits::Edit* e = find_edit(catalog, "apple-music-remove-personal-station-from-album");
        media::Media m = media_from_example(e->example);
        m = apply_repair(e->id, "apple-music", "linux", m);
        CHECK_STR(m.album, QString::fromUtf8("Crush"));
    }
    {
        // Windows-only repair: skipped on Linux, applied when simulating Windows.
        const edits::Edit* e = find_edit(catalog, "apple-music-split-combined-artist-and-album");
        CHECK(e != nullptr && e->platform == "windows");
        media::Media m = media_from_example(e->example);
        if (edits::platform_name() != "windows") {
            media::Media unchanged = apply_repair(e->id, "apple-music", edits::platform_name(), m);
            CHECK_STR(unchanged.artist, QString::fromUtf8("Bon Jovi — Crush"));
            CHECK(unchanged.album.isEmpty());
        }
        media::Media win = apply_repair(e->id, "apple-music", "windows", m);
        CHECK_STR(win.artist, "Bon Jovi");
        CHECK_STR(win.album, "Crush");
        // wrong player: untouched
        media::Media wrong = apply_repair(e->id, "spotify", "windows", m);
        CHECK_STR(wrong.artist, QString::fromUtf8("Bon Jovi — Crush"));
    }
    {
        const edits::Edit* e = find_edit(catalog, "apple-music-remove-incorrect-album-artist");
        media::Media m = media_from_example(e->example);
        media::Media win = apply_repair(e->id, "apple-music", "windows", m);
        CHECK(win.album_artist.isEmpty());
        CHECK_STR(win.artist, "Jennifer Lopez");
    }

    // Recommended replacements: on by default for apple-music.
    {
        media::Media m = benign;
        catalog.transform(m, "apple-music", s);
        CHECK_STR(m.album, "Dance Monkey");
    }
    {
        media::Media m;
        m.title = "Faded";
        m.artist = "Alan Walker";
        m.album = "Faded - EP";
        catalog.transform(m, "apple-music", s);
        CHECK_STR(m.album, "Faded");
    }
    {
        // Disabled recommended edit leaves the album alone; other players untouched.
        s.set_edit_enabled("apple-music-remove-album-suffix-single", false, true);
        media::Media m = benign;
        catalog.transform(m, "apple-music", s);
        CHECK_STR(m.album, "Dance Monkey - Single");
        s.set_edit_enabled("apple-music-remove-album-suffix-single", true, true);
        media::Media other = benign;
        catalog.transform(other, "spotify", s);
        CHECK_STR(other.album, "Dance Monkey - Single");
    }
}

// ------------------------------------------------------------- settings ----

static void test_settings(TempRoot& root) {
    const QString dir = make_config(root, "settings");
    {
        settings::SettingsManager s;
        s.set_custom_discord_application_id("123456789");
        s.set_edit_enabled("spotify-filter-advertisements", false, true);
        s.set_edit_enabled("some-optional-edit", true, false);
        s.set_presence_update_limiter_count(7);
        CHECK(s.save());                       // fresh profile: first save must work
        CHECK(QFile::exists(dir + "/settings.json"));
        CHECK(s.save());                       // overwrite also works
    }
    {
        settings::SettingsManager s;
        CHECK_STR(s.discord_application_id(), "123456789");
        CHECK(!s.edit_enabled("spotify-filter-advertisements", true));
        CHECK(s.edit_enabled("some-optional-edit", false));
        CHECK(s.presence_update_limiter_count() == 7);
        CHECK(s.edit_enabled("tidal-filter-bad-startup-media", true));
    }
    {
        // legacy 0.3 shape migrates to the original id arrays
        QFile f(dir + "/settings.json");
        CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(R"({"metadata_edits":{"enabled_filters":{"spotify-filter-advertisements":false},
                  "enabled_optional_edits":{"legacy-opt":true}}})");
        f.close();
        settings::SettingsManager s;
        CHECK(!s.edit_enabled("spotify-filter-advertisements", true));
        CHECK(s.edit_enabled("legacy-opt", false));
        CHECK(s.edit_enabled("tidal-filter-bad-startup-media", true));
        const QJsonObject me = s.sub("metadata_edits");
        CHECK(me.value("disabled_edits").isArray());
        CHECK(me.value("enabled_optional_edits").isArray());
        CHECK(!me.contains("enabled_filters"));
    }
}

// ----------------------------------------------------- presence format ----

static void test_presence(TempRoot& root) {
    make_config(root, "presence");
    presence::UpdateLimiter limiter;
    CHECK(limiter.try_acquire(0, 2, 5000) == 0);
    CHECK(limiter.try_acquire(100, 2, 5000) == 0);
    CHECK(limiter.try_acquire(200, 2, 5000) == 4800);
    CHECK(limiter.try_acquire(4900, 2, 5000) == 100);
    CHECK(limiter.try_acquire(5000, 2, 5000) == 0);
    limiter.reset();
    CHECK(limiter.size() == 0);
    CHECK(limiter.try_acquire(0, 1, 1000) == 0);
    CHECK(limiter.try_acquire(0, 1, 1000) == 1000);

    settings::SettingsManager s;
    media::Media m;
    m.title = "Song";
    m.artist = "Artist";
    m.album = "Album";
    m.player_name = "Spotify";
    m.player_id = "spotify";
    m.length_ms = 200000;
    m.position_ms = 30000;
    m.playing = true;
    const qint64 now = 1000000;
    api::music::AlbumInfo album;
    album.cover_url = "https://cover";
    album.album_url = "https://album";
    album.source = "deezer";

    presence::FormattedPresence f = presence::format_presence(s, m, album, now);
    CHECK(f.listening);
    // original card defaults: title line, artist line, album line (no prefixes)
    CHECK_STR(f.details, "Song");
    CHECK_STR(f.state, "Artist");
    CHECK_STR(f.status_display, "state");
    CHECK_STR(f.large_image, "https://cover");
    CHECK_STR(f.large_image_link, "https://album");
    CHECK_STR(f.large_image_text, "Album");
    CHECK_STR(f.small_image, "");
    // small player badge, tooltip is the player name
    presence::FormattedPresence badge =
        presence::format_presence(s, m, album, now, "https://player-icon", "https://player-large");
    CHECK_STR(badge.small_image, "https://player-icon");
    CHECK_STR(badge.small_image_text, "Spotify");
    CHECK_STR(badge.large_image, "https://cover");
    media::Media badge_paused = m;
    badge_paused.playing = false;
    CHECK_STR(presence::format_presence(s, badge_paused, album, now,
                                        "https://player-icon").small_image_text, "Spotify");
    // unnamed players still get a state tooltip
    media::Media anonymous = m;
    anonymous.player_name.clear();
    CHECK_STR(presence::format_presence(s, anonymous, album, now,
                                        "https://player-icon").small_image_text, "Playing");
    // player large image is the fallback when there is no cover art
    CHECK_STR(presence::format_presence(s, m, std::nullopt, now, {},
                                        "https://player-large").large_image,
              "https://player-large");
    // label line options, with and without a prefix
    s.set_image_text_type("player");
    CHECK_STR(presence::format_presence(s, m, album, now).large_image_text, "Spotify");
    s.set_album_prefix("on");
    CHECK_STR(presence::format_presence(s, m, album, now).large_image_text, "on Spotify");
    s.set_album_prefix("");
    s.set_image_text_type("off");
    CHECK_STR(presence::format_presence(s, m, album, now).large_image_text, "");
    s.set_image_text_type("album");
    s.set_show_cover_in_status(false);
    CHECK_STR(presence::format_presence(s, m, album, now).large_image, "");
    s.set_show_cover_in_status(true);
    CHECK(f.has_start && f.has_end);
    CHECK(f.start_timestamp == now - 30);
    CHECK(f.end_timestamp == now + 170);
    CHECK(f.button_count == 0);

    s.set_profile_display_type("title");
    f = presence::format_presence(s, m, album, now);
    CHECK_STR(f.status_display, "details");
    CHECK_STR(f.state, "Artist");
    CHECK_STR(f.details, "Song");
    s.set_artist_prefix("by");
    s.set_single_line_title_artist(true);
    f = presence::format_presence(s, m, album, now);
    CHECK_STR(f.details, "Song by Artist");
    s.set_single_line_title_artist(false);
    s.set_artist_prefix("");
    s.set_profile_display_type("artist");

    // paused + frozen: full frozen range; paused + not frozen: no timestamps
    media::Media paused = m;
    paused.playing = false;
    f = presence::format_presence(s, paused, album, now);
    CHECK(f.has_start && f.has_end);
    CHECK(f.start_timestamp == now - 30);
    CHECK(f.end_timestamp == now + 170);
    s.set_freeze_paused_progress(false);
    f = presence::format_presence(s, paused, album, now);
    CHECK(!f.has_start && !f.has_end);

    // buttons: custom first, then song link
    s.set_custom_button("My button", "https://custom");
    s.set_show_song_link_button(true);
    f = presence::format_presence(s, m, album, now);
    CHECK(f.button_count == 2);
    CHECK_STR(f.button_label[0], "My button");
    CHECK_STR(f.button_url[0], "https://custom");
    CHECK_STR(f.button_label[1], "Play on Deezer");
    CHECK_STR(f.button_url[1], "https://album");
    s.set_use_listening_activity_type(false);
    f = presence::format_presence(s, m, album, now);
    CHECK(!f.listening);
}

// ------------------------------------------------------ players database ----

static void test_players(TempRoot& root) {
    const QString dir = make_config(root, "players");
    // Shape mirrors the v3 live players.json: plain identifiers in
    // sources.lin_mpris, identity-qualified matchers in
    // experimental.lin_mpris_identity, icons in the root `icons` object.
    const QByteArray json = R"({"version":3,"latest":true,"players":[
      {"id":"feishin","name":"Feishin","url":"https://example.com/feishin",
       "sources":{"lin_mpris":["Feishin","org.jeffvli.feishin"]},
       "extra":{"discord_application_id":"111"}},
      {"id":"vacuumtube","name":"VacuumTube",
       "sources":{"web_domain":["youtube.com"]},
       "experimental":{"lin_mpris_identity":[{"service":"chromium","identity":"VacuumTube"}]}},
      {"id":"valent","name":"Valent","sources":{"lin_mpris":["Valent"]}},
      {"id":"outertune","name":"OuterTune",
       "experimental":{"lin_mpris_identity":[{"service":"Valent","identity":"OuterTune"}]}},
      {"id":"mpv-any","name":"mpv",
       "experimental":{"lin_mpris_identity":[{"service":"mpvclient","desktop_entry":"mpv"}]}},
      {"id":"inline","name":"Inline","sources":{"lin_mpris":[{"service":"chromium","identity":"Inline"}]}},
      {"id":"audacious","name":"Audacious","sources":{"lin_mpris":["audacious"]}},
      {"id":"unknown","name":"Unknown","sources":{}},
      {"name":"No id","sources":{"lin_mpris":["x"]}}
    ],"icons":{
      "feishin":[{"label":"logo-128","type":"png","url":"https://example.com/logo.png","md5":"00000000000000000000000000000000"},
                 {"label":"tray-menu","type":"ico","url":"https://example.com/tray.ico"}],
      "audacious":[{"label":"logo-128","type":"png","url":"https://example.com/aud.png"}]
    }})";
    const auto players = services::PlayersDatabase::parse_json(json);
    CHECK(players.size() == 9);   // 8 valid + builtin riff
    bool found_feishin = false, found_browser = false, found_audacious = false;
    bool found_riff = false, found_inline = false, found_mpv = false;
    for (const auto& p : players) {
        if (p.id == "feishin") {
            found_feishin = true;
            CHECK(p.matches("Feishin", "whatever", ""));
            CHECK(p.matches("org.jeffvli.feishin", "whatever", ""));
            CHECK(!p.matches("other", "whatever", ""));
            CHECK_STR(p.discord_application_id, "111");
            CHECK(p.icons.size() == 2);
        } else if (p.id == "vacuumtube") {
            found_browser = true;
            bool strong = false;
            CHECK(p.matches("chromium", "VacuumTube", "", &strong) && strong);
            CHECK(!p.matches("chromium", "vacuumtube", ""));   // spec: exact comparison
            CHECK(!p.matches("chromium", "other", ""));
        } else if (p.id == "audacious") {
            found_audacious = true;
            bool strong = true;
            CHECK(p.matches("audacious", "Audacious", "", &strong) && !strong);
        } else if (p.id == "riff") {
            found_riff = true;
            CHECK(p.matches("chromium", "Riff", ""));
        } else if (p.id == "inline") {
            found_inline = true;
            CHECK(p.matches("chromium", "Inline", ""));
        } else if (p.id == "mpv-any") {
            found_mpv = true;
            CHECK(p.matches("mpvclient", "whatever", "mpv"));
            CHECK(!p.matches("mpvclient", "whatever", "other"));
        }
    }
    CHECK(found_feishin && found_browser && found_audacious && found_riff
          && found_inline && found_mpv);

    // web players: xesam:url host maps a browser tab to the site player
    {
        const QByteArray web = R"({"version":3,"players":[
          {"id":"youtube","name":"YouTube",
           "sources":{"web_domain":["youtube.com","youtube-nocookie.com","youtu.be"]},
           "extra":{"discord_application_id":"1301894190904639559"}},
          {"id":"youtube-music","name":"YouTube Music",
           "sources":{"web_domain":["music.youtube.com"]}},
          {"id":"soundcloud","name":"SoundCloud","sources":{"web_domain":["soundcloud.com"]}}
        ],"icons":{"youtube":[{"label":"discord-small-image","type":"png","url":"https://x/yt-small.png"}]}})";
        const auto players = services::PlayersDatabase::parse_json(web);
        CHECK(players.size() == 4);   // 3 + builtin riff
        CHECK_STR(services::youtube_thumbnail_url(
                      "https://www.youtube.com/watch?v=caolKcI53xg"),
                  "https://i.ytimg.com/vi/caolKcI53xg/hqdefault.jpg");
        CHECK_STR(services::youtube_thumbnail_url("https://youtu.be/caolKcI53xg?t=10"),
                  "https://i.ytimg.com/vi/caolKcI53xg/hqdefault.jpg");
        CHECK_STR(services::youtube_thumbnail_url("https://www.youtube.com/shorts/abcdef12345"),
                  "https://i.ytimg.com/vi/abcdef12345/hqdefault.jpg");
        CHECK(services::youtube_thumbnail_url("https://example.com/watch?v=abc").isEmpty());
        CHECK(services::youtube_thumbnail_url("https://www.youtube.com/watch?v=short").isEmpty());
        const QString wdir = root.subdir("players_web");
        qputenv("NOWCAST_CONFIG_DIR", wdir.toUtf8());
        QFile cache2(wdir + "/players.json");
        CHECK(cache2.open(QIODevice::WriteOnly | QIODevice::Truncate));
        cache2.write(web);
        cache2.close();
        services::PlayersDatabase wdb;
        const auto yt = wdb.lookup("firefox", "Mozilla librewolf", "librewolf",
                                   "https://www.youtube.com/watch?v=caolKcI53xg");
        CHECK(yt && yt->id == "youtube");
        CHECK(yt && yt->discord_application_id == "1301894190904639559");
        CHECK(yt && services::find_player_icon_url(*yt, "discord-small-image")
                         == "https://x/yt-small.png");
        // music.youtube.com matches the longer domain, not plain youtube.com
        const auto ytm = wdb.lookup("firefox", "Mozilla librewolf", "librewolf",
                                    "https://music.youtube.com/watch?v=caolKcI53xg");
        CHECK(ytm && ytm->id == "youtube-music");
        const auto sc = wdb.lookup_url("https://soundcloud.com/someone/track");
        CHECK(sc && sc->id == "soundcloud");
        const auto mm = wdb.lookup_url("https://m.youtube.com/watch?v=caolKcI53xg");
        CHECK(mm && mm->id == "youtube");
        // MPRIS match still wins over the URL
        const auto riff = wdb.lookup("chromium", "Riff", "", "https://www.youtube.com/watch?v=x");
        CHECK(riff && riff->id == "riff");
        CHECK(!wdb.lookup_url("https://example.com/"));
    }

    // Windows SMTC and macOS bundle sources from the same players.json
    {
        const QByteArray native = R"({"version":3,"players":[
          {"id":"spotify","name":"Spotify",
           "sources":{"win_winrt":["Spotify.exe","SpotifyAB.SpotifyMusic_zpdnekdrzrea0!spotify"],
                      "mac_mediaremote":["com.spotify.client"]},
           "extra":{"discord_application_id":"111"}},
          {"id":"musicbee","name":"MusicBee",
           "sources":{"win_smtc":["C:\\Apps\\MusicBee\\MusicBee.exe"]}},
          {"id":"apple-music","name":"Apple Music",
           "sources":{"mac_bundle":["com.apple.Music"]}}
        ],"icons":{}})";
        const QString ndir = root.subdir("players_native");
        qputenv("NOWCAST_CONFIG_DIR", ndir.toUtf8());
        QFile cf(ndir + "/players.json");
        CHECK(cf.open(QIODevice::WriteOnly));
        cf.write(native);
        cf.close();
        services::PlayersDatabase ndb;
        const auto sp = ndb.lookup("Spotify.exe", "Spotify");
        CHECK(sp && sp->id == "spotify");
        CHECK(sp && sp->discord_application_id == "111");
        const auto sp2 = ndb.lookup("SpotifyAB.SpotifyMusic_zpdnekdrzrea0!SPOTIFY", "");
        CHECK(sp2 && sp2->id == "spotify");
        const auto mb = ndb.lookup("C:\\Portable\\MusicBee\\MusicBee.exe", "");
        CHECK(mb && mb->id == "musicbee");
        const auto mb2 = ndb.lookup("MusicBee.exe", "");
        CHECK(mb2 && mb2->id == "musicbee");
        const auto am = ndb.lookup("com.apple.Music", "Music");
        CHECK(am && am->id == "apple-music");
        // bundle id wins even when the localised app name differs
        const auto am2 = ndb.lookup("com.spotify.client", "Spotify");
        CHECK(am2 && am2->id == "spotify");
        CHECK(!ndb.lookup("Unknown.exe", "Unknown App"));
    }

    // Real cache-load path: identity-qualified matcher beats plain identifier,
    // and locally cached icon files are returned without a network fetch.
    {
        qputenv("NOWCAST_CONFIG_DIR", dir.toUtf8());
        QDir().mkpath(dir + "/icons/feishin");
        QFile icon(dir + "/icons/feishin/logo-128.png");
        CHECK(icon.open(QIODevice::WriteOnly));
        icon.write("not really a png");
        icon.close();
        QFile cache(dir + "/players.json");
        CHECK(cache.open(QIODevice::WriteOnly));
        cache.write(json);
        cache.close();
        services::PlayersDatabase db;
        CHECK(db.loaded());
        const auto outer = db.lookup("Valent", "OuterTune");
        CHECK(outer && outer->id == "outertune");
        const auto plain = db.lookup("Valent", "SomethingElse");
        CHECK(plain && plain->id == "valent");
        const auto vt = db.lookup("chromium", "VacuumTube");
        CHECK(vt && vt->id == "vacuumtube");
        const auto none = db.lookup("chromium", "Unknown-ish");
        CHECK(!none);
        CHECK_STR(db.logo_path("feishin"), dir + "/icons/feishin/logo-128.png");
        // tray-menu is missing locally → triggers fetch once, returns "" for now
        CHECK(db.menu_icon_path("feishin").isEmpty());
        CHECK(db.menu_icon_path("feishin").isEmpty());   // in-flight request is not repeated
        QFile tray(dir + "/icons/feishin/tray-menu.ico");
        CHECK(tray.open(QIODevice::WriteOnly));
        tray.write("ico");
        tray.close();
        CHECK_STR(db.menu_icon_path("feishin"), dir + "/icons/feishin/tray-menu.ico");
        CHECK(db.logo_path("unknown-player").isEmpty());
    }
}

// minimal one-shot HTTP server for the icon download check
static QByteArray g_icon_body;
static void serve_one_http(QTcpServer& server) {
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&server] {
        QTcpSocket* s = server.nextPendingConnection();
        QObject::connect(s, &QTcpSocket::readyRead, s, [s] {
            s->readAll();
            QByteArray resp = "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: "
                + QByteArray::number(g_icon_body.size()) + "\r\nConnection: close\r\n\r\n"
                + g_icon_body;
            s->write(resp);
            s->disconnectFromHost();
        });
    });
}

static void test_player_icon_download(TempRoot& root) {
    const QString dir = make_config(root, "icon_dl");
    qputenv("NOWCAST_PLAYERS_URL", "off");
    g_icon_body = QByteArray("\x89PNG\r\n\x1a\n icondata", 17);
    const QString md5 = QString::fromLatin1(
        QCryptographicHash::hash(g_icon_body, QCryptographicHash::Md5).toHex());

    QTcpServer server;
    CHECK(server.listen(QHostAddress::LocalHost, 0));
    serve_one_http(server);
    const QString url = QString("http://127.0.0.1:%1/logo.png").arg(server.serverPort());

    const QByteArray json = QString(R"({"version":3,"players":[
      {"id":"fetchme","name":"Fetch Me","sources":{"lin_mpris":["fetchme"]}}],
      "icons":{"fetchme":[{"label":"logo-128","type":"png","url":"%1","md5":"%2"}]}})")
        .arg(url, md5).toUtf8();
    QFile cache(dir + "/players.json");
    CHECK(cache.open(QIODevice::WriteOnly));
    cache.write(json);
    cache.close();

    services::PlayersDatabase db;
    bool ready = false;
    QString ready_id;
    QObject::connect(&db, &services::PlayersDatabase::icon_ready,
                     [&](const QString& id) { ready = true; ready_id = id; });
    CHECK(db.logo_path("fetchme").isEmpty());   // triggers the download
    CHECK(wait_until([&] { return ready; }));
    CHECK_STR(ready_id, "fetchme");
    const QString expected = dir + "/icons/fetchme/logo-128.png";
    CHECK_STR(db.logo_path("fetchme"), expected);
    QFile f(expected);
    CHECK(f.open(QIODevice::ReadOnly));
    CHECK(f.readAll() == g_icon_body);

    // md5 mismatch: rejected and never cached
    const QString dir2 = make_config(root, "icon_dl_bad");
    QTcpServer server2;
    CHECK(server2.listen(QHostAddress::LocalHost, 0));
    serve_one_http(server2);
    const QByteArray bad = QString(R"({"version":3,"players":[
      {"id":"bad","name":"Bad","sources":{"lin_mpris":["bad"]}}],
      "icons":{"bad":[{"label":"logo-128","type":"png","url":"http://127.0.0.1:%1/l.png",
                       "md5":"ffffffffffffffffffffffffffffffff"}]}})")
        .arg(server2.serverPort()).toUtf8();
    QFile c2(dir2 + "/players.json");
    CHECK(c2.open(QIODevice::WriteOnly));
    c2.write(bad);
    c2.close();
    services::PlayersDatabase db2;
    bool bad_ready = false;
    QObject::connect(&db2, &services::PlayersDatabase::icon_ready,
                     [&](const QString&) { bad_ready = true; });
    CHECK(db2.logo_path("bad").isEmpty());
    wait_until([&] { return bad_ready || QFile::exists(dir2 + "/icons/bad/logo-128.png"); }, 1500);
    CHECK(!bad_ready);
    CHECK(!QFile::exists(dir2 + "/icons/bad/logo-128.png"));
}

static void test_stats(TempRoot& root) {
    const QString dir = make_config(root, "stats");
    QFile::remove(dir + "/stats.json");
    stats::StatsService svc;
    media::PlayerInfo p;
    p.id = "p1";
    p.name = "P1";
    media::Media m;
    m.title = "Song A";
    m.artist = "Artist A";
    m.playing = true;
    qint64 t = 1'000'000;
    svc.on_media_at(p, m, t);            // baseline, no accumulation
    svc.on_media_at(p, m, t + 1000);     // +1s
    svc.on_media_at(p, m, t + 6000);     // +5s
    svc.on_media_at(p, m, t + 66000);    // 60s gap > cap: slept, not counted
    svc.on_media_at(p, m, t + 67000);    // +1s
    auto s = svc.snapshot();
    CHECK(s.total_ms == 7000);
    CHECK(s.today_ms == 7000);
    CHECK(s.total_plays == 0);
    qint64 cur = t + 67000;
    for (int i = 0; i < 5; ++i) { cur += 5000; svc.on_media_at(p, m, cur); }
    s = svc.snapshot();
    CHECK(s.total_ms == 32000);
    CHECK(s.total_plays == 1);           // counted once at the 30s threshold
    CHECK(s.week_ms == 32000);
    CHECK(s.top_artists.size() == 1);
    CHECK_STR(s.top_artists.first().artist, "Artist A");
    CHECK(s.top_tracks.size() == 1);
    CHECK(s.top_tracks.first().plays == 1);
    CHECK(s.recent_days.size() == 14);
    CHECK(s.recent_days.last().ms == 32000);

    // paused time never accumulates
    m.playing = false;
    cur += 1000;
    svc.on_media_at(p, m, cur);
    cur += 5000;
    svc.on_media_at(p, m, cur);
    CHECK(svc.snapshot().total_ms == 32000);

    // a new track restarts the play threshold
    media::Media m2;
    m2.title = "Song B";
    m2.artist = "Artist B";
    m2.playing = true;
    cur += 1000;
    svc.on_media_at(p, m2, cur);
    cur += 1000;
    svc.on_media_at(p, m2, cur);
    s = svc.snapshot();
    CHECK(s.total_ms == 33000);
    CHECK(s.total_plays == 1);           // Song B not counted yet
    CHECK(s.top_artists.size() == 2);

    // persistence
    svc.save();
    CHECK(QFile::exists(dir + "/stats.json"));
    stats::StatsService reloaded;
    const auto r = reloaded.snapshot();
    CHECK(r.total_ms == 33000);
    CHECK(r.total_plays == 1);
    CHECK(r.top_tracks.size() == 2);
    CHECK_STR(r.top_tracks.first().title, "Song A");
    reloaded.clear();
    CHECK(reloaded.snapshot().total_ms == 0);
    CHECK(reloaded.snapshot().total_plays == 0);
    CHECK(stats::StatsService().snapshot().total_ms == 0);
}

static void test_version_compare() {
    CHECK(services::version_is_newer("v0.9.0", "0.8.0"));
    CHECK(services::version_is_newer("0.10.0", "0.9.9"));
    CHECK(services::version_is_newer("v1.0", "0.99.99"));
    CHECK(services::version_is_newer("v0.8.1", "0.8.0"));
    CHECK(services::version_is_newer("0.8.1-beta.1", "0.8.0"));
    CHECK(!services::version_is_newer("v0.8.0", "0.8.0"));
    CHECK(!services::version_is_newer("v0.7.9", "0.8.0"));
    CHECK(!services::version_is_newer("", "0.8.0"));
    CHECK(!services::version_is_newer("v0.8.0", "0.8.0-rc.2"));
}

static void test_mpris_preprocess() {
    auto id = [](const char* bus) { return media::preprocess_mpris_id(QString::fromLatin1(bus)); };
    CHECK_STR(id("org.mpris.MediaPlayer2.strawberry"), "strawberry");
    CHECK_STR(id("org.mpris.MediaPlayer2.spotify.instance8310"), "spotify");
    CHECK_STR(id("org.mpris.MediaPlayer2.firefox.instance_1_579"), "firefox");
    CHECK_STR(id("org.mpris.MediaPlayer2.youtube-music.instance1234"), "youtube-music");
    CHECK_STR(id("org.mpris.MediaPlayer2.Valent.player123"), "Valent");
    CHECK_STR(id("org.mpris.MediaPlayer2.kdeconnect.mpris_ab12cd"), "kdeconnect");
    CHECK_STR(id("org.mpris.MediaPlayer2.jellyfin.profile_ab12cd"), "jellyfin");
    CHECK_STR(id("org.mpris.MediaPlayer2.GSConnect.player1"), "GSConnect");
    CHECK_STR(id("org.mpris.MediaPlayer2.mpd.1234"), "mpd");
    CHECK_STR(id("org.mpris.MediaPlayer2.chromium.instance2451"), "chromium");
}

// ---------------------------------------------------------------- pipeline ----

static void test_pipeline(TempRoot& root) {
    make_config(root, "pipeline");
    settings::SettingsManager s;
    media::PlayerInfo player;
    player.bus_name = "org.mpris.MediaPlayer2.apple-music";
    player.id = "apple-music";
    player.name = "Apple Music";
    player.enabled = true;
    media::Media m;
    m.title = "Dance Monkey";
    m.artist = "Tones And I";
    m.album = "Dance Monkey - Single";
    pipeline::PipelineMedia pm{player, m, {}};
    CHECK(pipeline::passes_filters(pm, s));
    pipeline::apply_preset_edits(pm, s);
    CHECK_STR(pm.media.album, "Dance Monkey");

    // custom edit rule
    QJsonArray rules;
    QJsonObject r;
    r["attribute"] = "title";
    r["search"] = "Monkey";
    r["replace"] = "Days";
    rules.append(r);
    s.set_custom_edits(rules);
    pipeline::apply_custom_edits(pm, s);
    CHECK_STR(pm.media.title, "Dance Days");

    // disabled player fails the filter
    pipeline::PipelineMedia off{player, m, {}};
    off.player.enabled = false;
    CHECK(!pipeline::passes_filters(off, s));
}

static void test_pipeline_generation(TempRoot& root) {
    make_config(root, "pipeline_gen");
    settings::SettingsManager s;
    pipeline::Pipeline p;
    p.set_settings(&s);
    QVector<QString> consumed;
    p.set_consumer([&](const pipeline::PipelineMedia& pm) { consumed.append(pm.media.title); });
    QVector<std::function<void(std::optional<api::music::AlbumInfo>)>> pending;
    p.set_amender([&](const media::Media&,
                      std::function<void(std::optional<api::music::AlbumInfo>)> done) {
        pending.append(std::move(done));
    });
    media::PlayerInfo player;
    player.id = "fake";
    player.name = "Fake";
    player.bus_name = "org.mpris.MediaPlayer2.fake";
    player.enabled = true;
    media::Media a;
    a.title = "A";
    a.artist = "X";
    media::Media b;
    b.title = "B";
    b.artist = "Y";
    p.on_media_updated(player, a);
    p.on_media_updated(player, b);
    CHECK(pending.size() == 2);
    pending[0](std::nullopt);           // stale result for A: must be dropped
    CHECK(consumed.isEmpty());
    pending[1](std::nullopt);           // current result for B: delivered
    CHECK(consumed.size() == 1);
    CHECK_STR(consumed.value(0), "B");
}

// ------------------------------------------------------------------- loon ----

static QByteArray pb_msg_hello(const QString& base, const QString& cid,
                               const QByteArray& secret, quint64 chunk = 4,
                               quint64 max_size = 1024, quint32 cache = 60) {
    QByteArray constraints;
    api::pb::put_uint(constraints, 1, chunk);
    api::pb::put_uint(constraints, 2, max_size);
    api::pb::put_bytes(constraints, 3, "image/png");
    api::pb::put_bytes(constraints, 3, "image/jpeg");
    api::pb::put_uint(constraints, 4, cache);
    QByteArray hello;
    api::pb::put_bytes(hello, 1, base.toUtf8());
    api::pb::put_bytes(hello, 2, cid.toUtf8());
    api::pb::put_bytes(hello, 3, secret);
    api::pb::put_bytes(hello, 4, constraints);
    QByteArray out;
    api::pb::put_bytes(out, 1, hello);
    return out;
}

static QByteArray pb_msg_request(quint64 id, const QString& path) {
    QByteArray req;
    api::pb::put_uint(req, 1, id);
    api::pb::put_bytes(req, 3, path.toUtf8());
    QByteArray out;
    api::pb::put_bytes(out, 2, req);
    return out;
}

static QByteArray pb_msg_success(quint64 id) {
    QByteArray s;
    api::pb::put_uint(s, 1, id);
    QByteArray out;
    api::pb::put_bytes(out, 3, s);
    return out;
}

static bool wait_until(const std::function<bool()>& cond, int timeout_ms) {
    QElapsedTimer t;
    t.start();
    while (!cond() && t.elapsed() < timeout_ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return cond();
}

struct FakeLoonServer : public QObject {
    QWebSocketServer server{"loon-test", QWebSocketServer::NonSecureMode};
    QWebSocket* sock = nullptr;
    int connections = 0;
    QString cid = "cid";
    QByteArray secret = "0123456789abcdef";
    QVector<QByteArray> received;

    bool listen() { return server.listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return server.serverPort(); }

    void install() {
        connect(&server, &QWebSocketServer::newConnection, this, [this] {
            sock = server.nextPendingConnection();
            ++connections;
            received.clear();
            connect(sock, &QWebSocket::binaryMessageReceived, this,
                    [this](const QByteArray& m) { received.append(m); });
            sock->sendBinaryMessage(pb_msg_hello("http://ex", cid, secret));
        });
    }
    void send(const QByteArray& msg) { if (sock) sock->sendBinaryMessage(msg); }
};

static void test_loon() {
    FakeLoonServer fake;
    fake.install();
    CHECK(fake.listen());

    api::LoonClient client(QString("ws://127.0.0.1:%1").arg(fake.port()));
    int invalidated = 0;
    int ready_events = 0;
    QObject::connect(&client, &api::LoonClient::urls_invalidated, [&] { ++invalidated; });
    QObject::connect(&client, &api::LoonClient::ready_changed, [&] {
        if (client.ready()) ++ready_events;
    });

    client.start();
    // queued before Hello arrives: resolves once the session is ready
    QString queued_url;
    client.register_content("abc", "image/png", "p.png", 3000,
                            [&](QString url) { queued_url = url; });
    CHECK(wait_until([&] { return !queued_url.isEmpty(); }));
    CHECK(queued_url.endsWith("/p.png"));
    CHECK(queued_url.contains("/cid/"));
    CHECK(ready_events == 1);
    CHECK(client.ready());

    // known HMAC vector (computed independently with Python hmac/base64)
    QString url;
    client.register_content("PNGDATA12345", "image/png", "x.png", 1000,
                            [&](QString u) { url = u; });
    CHECK_STR(url, "http://ex/cid/6MEPKwwj7tgcYyEbf6xgnFA-fNDcGg0W4E363RDJ76s/x.png");
    CHECK_STR(client.url_for("x.png"), url);
    CHECK(client.url_for("missing.png").isEmpty());

    // requested content: ContentHeader + chunks (chunk_size 4)
    fake.send(pb_msg_request(1, "x.png"));
    CHECK(wait_until([&] { return fake.received.size() >= 4; }));
    QByteArray header_body, chunks_data;
    int header_field = 0, chunk_count = 0;
    for (const QByteArray& raw : fake.received) {
        api::pb::Reader outer(raw);
        while (!outer.at_end()) {
            int wire = 0;
            const auto field = outer.tag(wire);
            if (!field) break;
            CHECK(wire == 2);
            const QByteArray body = outer.read_len();
            if (*field == 2) {
                header_field = *field;
                header_body = body;
            } else if (*field == 3) {
                ++chunk_count;
                api::pb::Reader cr(body);
                quint64 rid = 0, seq = 0;
                QByteArray data;
                while (!cr.at_end()) {
                    int w = 0;
                    const auto f = cr.tag(w);
                    if (!f) break;
                    if (*f == 1 && w == 0) rid = cr.read_uint();
                    else if (*f == 2 && w == 0) seq = cr.read_uint();
                    else if (*f == 3 && w == 2) data = cr.read_len();
                    else cr.skip(w);
                }
                CHECK(rid == 1);
                CHECK(seq == quint64(chunk_count - 1));
                chunks_data += data;
            }
        }
    }
    CHECK(header_field == 2);
    CHECK(chunk_count == 3);   // 12 bytes / chunk_size 4
    CHECK_STR(QString::fromLatin1(chunks_data), "PNGDATA12345");
    {
        api::pb::Reader r(header_body);
        quint64 rid = 0, size = 0, cache = 0;
        QString type, filename;
        while (!r.at_end()) {
            int w = 0;
            const auto f = r.tag(w);
            if (!f) break;
            if (*f == 1 && w == 0) rid = r.read_uint();
            else if (*f == 2 && w == 2) type = QString::fromUtf8(r.read_len());
            else if (*f == 3 && w == 0) size = r.read_uint();
            else if (*f == 4 && w == 0) cache = r.read_uint();
            else if (*f == 5 && w == 2) filename = QString::fromUtf8(r.read_len());
            else r.skip(w);
        }
        CHECK(rid == 1);
        CHECK_STR(type, "image/png");
        CHECK(size == 12);
        CHECK(cache == 60);
        CHECK_STR(filename, "x.png");
    }

    fake.send(pb_msg_success(1));

    // unknown path → EmptyResponse{request_id}
    fake.received.clear();
    fake.send(pb_msg_request(2, "missing.png"));
    CHECK(wait_until([&] { return !fake.received.isEmpty(); }));
    {
        api::pb::Reader outer(fake.received.first());
        int wire = 0;
        const auto field = outer.tag(wire);
        CHECK(field.has_value() && *field == 1 && wire == 2);
        const QByteArray body = outer.read_len();
        api::pb::Reader r(body);
        int w2 = 0;
        const auto f2 = r.tag(w2);
        CHECK(f2.has_value() && *f2 == 1 && w2 == 0 && r.read_uint() == 2);
    }

    // disconnect → URLs invalidated → automatic reconnect with a new session
    fake.cid = "cid2";
    fake.secret = "another-secret-01";
    fake.sock->close();
    CHECK(wait_until([&] { return invalidated == 1 && !client.ready(); }));
    CHECK(client.url_for("x.png").isEmpty());
    CHECK(wait_until([&] { return client.ready() && fake.connections >= 2; }, 6000));
    CHECK_STR(client.client_id(), "cid2");
    QString url2;
    client.register_content("abc", "image/png", "x.png", 1000,
                            [&](QString u) { url2 = u; });
    CHECK(url2.contains("/cid2/"));
    CHECK(url2 != url);

    client.stop();
    CHECK(!client.ready());
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    TempRoot root;
    CHECK(root.dir.isValid());
    test_edits(root);
    test_settings(root);
    test_presence(root);
    test_players(root);
    test_player_icon_download(root);
    test_mpris_preprocess();
    test_version_compare();
    test_stats(root);
    test_pipeline(root);
    test_pipeline_generation(root);
    test_loon();
    if (g_failed == 0) {
        std::fprintf(stderr, "all tests passed\n");
        return 0;
    }
    std::fprintf(stderr, "%d check(s) failed\n", g_failed);
    return 1;
}
