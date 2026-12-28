// presence formatting and rate limiting, pure logic shared by DiscordPresence
// and the settings preview (no discord-rpc dependency, unit-testable).
#pragma once

#include "media.h"
#include "music_api.h"
#include "settings.h"

#include <QDateTime>
#include <QString>
#include <QVector>
#include <optional>

namespace presence {

// Sliding-window limiter: at most `count` acquisitions per `window_ms`.
class UpdateLimiter {
public:
    // Returns 0 when allowed (and records the event), otherwise the delay in
    // ms after which another attempt should be made.
    qint64 try_acquire(qint64 now_ms, int count, qint64 window_ms) {
        count = qMax(1, count);
        window_ms = qMax<qint64>(0, window_ms);
        while (!times_.isEmpty() && times_.first() <= now_ms - window_ms)
            times_.removeFirst();
        if (times_.size() < count) {
            times_.append(now_ms);
            return 0;
        }
        return qMax<qint64>(1, times_.first() + window_ms - now_ms);
    }
    void reset() { times_.clear(); }
    int size() const { return times_.size(); }

private:
    QVector<qint64> times_;
};

struct FormattedPresence {
    bool listening = true;
    QString details;              // first card line
    QString state;                // second line / status display target
    QString status_display;       // "details" | "state" | "name"
    QString large_image;          // cover URL (or player fallback) → assets.large_image
    QString large_image_link;     // album/song URL → assets.large_url (click target)
    QString large_image_text;
    QString small_image;          // player badge URL → assets.small_image
    QString small_image_text;     // player name (or Playing/Paused) → assets.small_text
    QString button_label[2];
    QString button_url[2];
    int button_count = 0;
    bool has_start = false;
    bool has_end = false;
    qint64 start_timestamp = 0;   // unix seconds
    qint64 end_timestamp = 0;
};

inline QString play_source_name(const QString& source) {
    if (source == "deezer") return QStringLiteral("Deezer");
    if (source == "itunes") return QStringLiteral("Apple Music");
    if (source == "spotify") return QStringLiteral("Spotify");
    if (source == "tidal") return QStringLiteral("TIDAL");
    return QStringLiteral("Apple Music");
}

inline FormattedPresence format_presence(const settings::SettingsManager& s,
                                         const media::Media& m,
                                         const std::optional<api::music::AlbumInfo>& album,
                                         qint64 now_s,
                                         const QString& small_image_url = QString(),
                                         const QString& large_fallback_url = QString()) {
    FormattedPresence f;
    f.listening = s.use_listening_activity_type();

    const QString title = m.title.isEmpty() ? m.album : m.title;
    const QString artist = m.artist;
    const QString profile = s.profile_display_type();

    // second line + status display target
    if (profile == "title") {
        f.state = artist;
        f.status_display = "details";   // "Listening to <title>"
    } else if (profile == "player_name") {
        f.state = m.player_name;
        f.status_display = "state";
    } else if (profile == "media_type") {
        f.state = "Music";
        f.status_display = "state";
    } else { // artist (default)
        f.state = artist;
        f.status_display = "state";
    }

    if (s.single_line_title_artist()) {
        f.details = title;
        if (!artist.isEmpty()) {
            const QString pre = s.artist_prefix();
            f.details += (pre.isEmpty() ? " " : " " + pre + " ") + artist;
        }
    } else if (!artist.isEmpty() && !s.artist_prefix().isEmpty() && profile != "title") {
        f.details = title + " " + s.artist_prefix() + " " + artist;
    } else {
        f.details = title;
    }
    if (title.isEmpty()) f.details = artist;

    // timestamps / progress
    const bool freeze = !m.playing && s.freeze_paused_progress();
    if (m.length_ms && *m.length_ms > 0 && m.position_ms && *m.position_ms >= 0) {
        const qint64 pos_s = *m.position_ms / 1000;
        const qint64 len_s = *m.length_ms / 1000;
        if (m.playing) {
            f.has_start = true;
            f.has_end = true;
            f.start_timestamp = now_s - pos_s;
            f.end_timestamp = now_s + (len_s - pos_s);
        } else if (freeze) {
            // paused: show the frozen range (00:00 ---- 03:06) like the original
            f.has_start = true;
            f.has_end = true;
            f.start_timestamp = now_s - pos_s;
            f.end_timestamp = now_s + (len_s - pos_s);
        }
    }

    // cover + label line; clicking the cover opens the album/song page.
    // Without a cover, fall back to the player's Discord large image.
    if (album && !album->cover_url.isEmpty() && s.show_cover_in_status())
        f.large_image = album->cover_url;
    else if (large_fallback_url.size() > 0 && s.show_cover_in_status())
        f.large_image = large_fallback_url;
    if (album && !album->album_url.isEmpty()) f.large_image_link = album->album_url;
    // small badge in the corner of the cover: the player logo, tooltip = player name
    if (!small_image_url.isEmpty()) {
        f.small_image = small_image_url;
        f.small_image_text = !m.player_name.isEmpty()
            ? m.player_name
            : (m.playing ? QStringLiteral("Playing") : QStringLiteral("Paused"));
    }
    const QString text_type = s.image_text_type();
    QString image_label;
    if (text_type == "player") image_label = m.player_name;
    else if (text_type == "album") image_label = m.album;
    if (!image_label.isEmpty()) {
        const QString pre = s.album_prefix();
        f.large_image_text = pre.isEmpty() ? image_label : pre + " " + image_label;
    }

    // buttons: custom button first, then the song link
    if (!s.custom_button_text().isEmpty() && !s.custom_button_url().isEmpty()) {
        f.button_label[f.button_count] = s.custom_button_text();
        f.button_url[f.button_count] = s.custom_button_url();
        f.button_count++;
    }
    if (s.show_song_link_button() && album && !album->album_url.isEmpty()
        && f.button_count < 2) {
        f.button_label[f.button_count] = QStringLiteral("Play on %1").arg(
            play_source_name(album->source));
        f.button_url[f.button_count] = album->album_url;
        f.button_count++;
    }
    return f;
}

} // namespace presence
