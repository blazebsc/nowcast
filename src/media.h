// media::Media and friends: mirrors the original's core data types
#pragma once

#include <QString>
#include <QUrl>
#include <optional>

namespace media {

// The current media state, as reported by a player source.
struct Media {
    QString title;
    QString artist;
    QString album;
    QString album_artist;
    std::optional<qint64> length_ms;
    std::optional<qint64> position_ms;   // position at position_timestamp
    qint64 position_timestamp_ms = 0;    // wall clock when position was taken
    double rate = 1.0;
    bool playing = false;
    QString art_url;                     // MPRIS mpris:artUrl (may be file:// or https://)
    QString url;                         // MPRIS xesam:url (web player / stream source URL)
    QString player_id;                   // MPRIS name minus instance suffix
    QString player_name;                 // Identity property (e.g. "Spotify")

    bool is_empty() const { return title.isEmpty() && artist.isEmpty() && album.isEmpty(); }
    qint64 current_position_ms() const {
        if (!position_ms) return -1;
        if (!playing) return *position_ms;
        qint64 delta = 0;
        // caller supplies clock; kept simple: extrapolate in observer before emitting
        return *position_ms + delta;
    }
};

// Identifies a media player source (MPRIS bus name)
struct PlayerInfo {
    QString bus_name;      // full bus name / platform session key (unique per instance)
    QString id;            // canonical player id ("spotify", "riff", "youtube") or raw service id
    QString service_id;    // raw backend id before player-database resolution ("chromium", "firefox")
    QString name;          // display name ("Spotify", "Riff", ...)
    QString desktop_entry; // DesktopEntry property (identity-qualified matching)
    bool enabled = true;
};

} // namespace media
