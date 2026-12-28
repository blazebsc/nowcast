// stats::StatsService — local listening statistics ("Nowcast Wrapped").
// Accumulates listening time per day, artist and track while media is playing
// and persists a compact JSON file in the config directory. Nothing leaves
// the machine.
#pragma once

#include "media.h"
#include "settings.h"

#include <QDate>
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QVector>
#include <algorithm>

namespace stats {

struct Entry {
    QString artist;
    QString title;
    qint64 ms = 0;
    int plays = 0;
    qint64 last_played_s = 0;
};

struct DayEntry {
    QString date;   // yyyy-MM-dd
    qint64 ms = 0;
};

struct Snapshot {
    qint64 total_ms = 0;
    int total_plays = 0;
    qint64 today_ms = 0;
    qint64 week_ms = 0;
    int artist_count = 0;
    int track_count = 0;
    QVector<Entry> top_artists;   // by ms, desc
    QVector<Entry> top_tracks;    // by ms, desc
    QVector<DayEntry> recent_days; // oldest → newest, last 14 days
};

class StatsService : public QObject {
    Q_OBJECT
public:
    // Listening time only counts as a "play" after this much of a track.
    static constexpr qint64 kPlayThresholdMs = 30000;

    explicit StatsService(QObject* parent = nullptr) : QObject(parent) {
        save_timer_.setInterval(20000);
        save_timer_.setSingleShot(true);
        connect(&save_timer_, &QTimer::timeout, this, &StatsService::save);
        load();
    }
    ~StatsService() override { if (dirty_) save(); }

    // Feed every player media update. Wall-clock based accumulation is capped
    // at kMaxTickMs so a suspended machine does not count as listened time.
    void on_media(const media::PlayerInfo& player, const media::Media& m) {
        on_media_at(player, m, QDateTime::currentMSecsSinceEpoch());
    }

    void on_media_at(const media::PlayerInfo& player, const media::Media& m, qint64 now_ms) {
        const QString track_key = m.artist + u'\x1f' + m.title;
        auto& last = playing_state_[player.id];
        if (last.track_key == track_key && last.playing && m.playing) {
            const qint64 delta = now_ms - last.wall_ms;
            if (delta > 0 && delta <= kMaxTickMs)
                accumulate(player, m, track_key, delta);
        }
        // New track on this player: restart the per-track accumulator; the
        // play is counted once the new track crosses the threshold.
        if (last.track_key != track_key) {
            last_track_ms_[player.id] = 0;
            last_counted_play_[player.id] = false;
        }
        last.track_key = track_key;
        last.wall_ms = now_ms;
        last.playing = m.playing;
    }

    Snapshot snapshot() const {
        Snapshot s;
        s.total_ms = total_ms_;
        s.total_plays = total_plays_;
        const QDate today = QDate::currentDate();
        const QString today_key = today.toString(Qt::ISODate);
        s.today_ms = days_.value(today_key, 0);
        for (int i = 0; i < 7; ++i)
            s.week_ms += days_.value(today.addDays(-i).toString(Qt::ISODate), 0);
        s.artist_count = artists_.size();
        s.track_count = tracks_.size();
        for (auto it = artists_.begin(); it != artists_.end(); ++it) {
            Entry e;
            e.artist = it.key();
            e.ms = it.value();
            s.top_artists.append(e);
        }
        std::sort(s.top_artists.begin(), s.top_artists.end(),
                  [](const Entry& a, const Entry& b) { return a.ms > b.ms; });
        if (s.top_artists.size() > 8) s.top_artists.resize(8);
        for (const Entry& t : tracks_) {
            if (s.top_tracks.size() < 8) {
                s.top_tracks.append(t);
                std::sort(s.top_tracks.begin(), s.top_tracks.end(),
                          [](const Entry& a, const Entry& b) { return a.ms > b.ms; });
            } else if (t.ms > s.top_tracks.last().ms) {
                s.top_tracks.last() = t;
                std::sort(s.top_tracks.begin(), s.top_tracks.end(),
                          [](const Entry& a, const Entry& b) { return a.ms > b.ms; });
            }
        }
        for (int i = 13; i >= 0; --i) {
            const QString d = today.addDays(-i).toString(Qt::ISODate);
            s.recent_days.append({d, days_.value(d, 0)});
        }
        return s;
    }

    void clear() {
        total_ms_ = 0;
        total_plays_ = 0;
        days_.clear();
        artists_.clear();
        tracks_.clear();
        playing_state_.clear();
        last_track_ms_.clear();
        last_counted_play_.clear();
        dirty_ = true;
        emit stats_changed();
        save();
    }

public slots:
    void save() {
        if (!dirty_) return;
        QJsonObject root;
        root["version"] = 1;
        root["total_ms"] = total_ms_;
        root["total_plays"] = total_plays_;
        QJsonObject days;
        for (auto it = days_.begin(); it != days_.end(); ++it) days[it.key()] = it.value();
        root["days"] = days;
        QJsonObject artists;
        for (auto it = artists_.begin(); it != artists_.end(); ++it) artists[it.key()] = it.value();
        root["artists"] = artists;
        QJsonArray tracks;
        for (const Entry& t : tracks_) {
            QJsonObject o;
            o["artist"] = t.artist;
            o["title"] = t.title;
            o["ms"] = t.ms;
            o["plays"] = t.plays;
            o["last"] = qint64(t.last_played_s);
            tracks.append(o);
        }
        root["tracks"] = tracks;
        const QString path = settings::config_dir() + "/stats.json";
        QFile f(path + ".tmp");
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
        f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        f.close();
        QFile::remove(path);
        if (!QFile::rename(path + ".tmp", path)) return;
        dirty_ = false;
    }

    void load() {
        QFile f(settings::config_dir() + "/stats.json");
        if (!f.open(QIODevice::ReadOnly)) return;
        const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
        total_ms_ = qint64(root.value("total_ms").toDouble());
        total_plays_ = root.value("total_plays").toInt();
        const QJsonObject days = root.value("days").toObject();
        for (auto it = days.begin(); it != days.end(); ++it)
            days_.insert(it.key(), qint64(it.value().toDouble()));
        const QJsonObject artists = root.value("artists").toObject();
        for (auto it = artists.begin(); it != artists.end(); ++it)
            artists_.insert(it.key(), qint64(it.value().toDouble()));
        for (const auto& v : root.value("tracks").toArray()) {
            const QJsonObject o = v.toObject();
            Entry t;
            t.artist = o.value("artist").toString();
            t.title = o.value("title").toString();
            t.ms = qint64(o.value("ms").toDouble());
            t.plays = o.value("plays").toInt();
            t.last_played_s = qint64(o.value("last").toDouble());
            if (!t.title.isEmpty()) tracks_.append(t);
        }
    }

signals:
    void stats_changed();

private:
    struct PlayState {
        QString track_key;
        qint64 wall_ms = 0;
        bool playing = false;
    };

    static QString track_key_of(const media::Media& m) {
        return m.artist + u'\x1f' + m.title;
    }

    Entry* find_track(const QString& artist, const QString& title) {
        for (Entry& e : tracks_)
            if (e.artist == artist && e.title == title) return &e;
        return nullptr;
    }

    void accumulate(const media::PlayerInfo& player, const media::Media& m,
                    const QString& track_key, qint64 delta) {
        if (m.title.isEmpty()) return;
        total_ms_ += delta;
        days_[QDate::currentDate().toString(Qt::ISODate)] += delta;
        const QString artist = m.artist.isEmpty() ? QStringLiteral("Unknown artist") : m.artist;
        artists_[artist] += delta;
        Entry* track = find_track(artist, m.title);
        if (!track) {
            Entry e;
            e.artist = artist;
            e.title = m.title;
            tracks_.append(e);
            track = &tracks_.last();
        }
        track->ms += delta;
        track->last_played_s = QDateTime::currentSecsSinceEpoch();
        last_track_ms_[player.id] += delta;
        if (!last_counted_play_.value(player.id, false)
            && last_track_ms_.value(player.id, 0) >= kPlayThresholdMs) {
            track->plays++;
            total_plays_++;
            last_counted_play_[player.id] = true;
        }
        dirty_ = true;
        if (!save_timer_.isActive()) save_timer_.start();
    }

    static constexpr qint64 kMaxTickMs = 10000;

    qint64 total_ms_ = 0;
    int total_plays_ = 0;
    QHash<QString, qint64> days_;
    QHash<QString, qint64> artists_;
    QVector<Entry> tracks_;
    QHash<QString, PlayState> playing_state_;
    QHash<QString, qint64> last_track_ms_;
    QHash<QString, bool> last_counted_play_;
    QTimer save_timer_;
    bool dirty_ = false;
};

} // namespace stats
