// pipeline::Pipeline — the original routes every MediaOrigin through
// Filter → Transformer → Amender → Consumer. This is the same shape with
// std::function hooks (the original uses typed hook classes: pipeline::Filter,
// pipeline::Transformer, pipeline::Amender, pipeline::Consumer).
//
// The preset filters and replacements come from the exact embedded preset
// JSON via edits::PresetCatalog; user-defined regex rules run afterwards.
#pragma once

#include "edits_engine.h"
#include "media.h"
#include "music_api.h"
#include "settings.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QRegularExpression>
#include <functional>
#include <memory>
#include <optional>

using namespace Qt::Literals::StringLiterals;

namespace pipeline {

struct PipelineMedia {
    media::PlayerInfo player;
    media::Media media;
    std::optional<api::music::AlbumInfo> album;   // filled by the amender
};

// definitions::filters::DiscordSharingPolicy + raw_filters + preset transforms
inline bool passes_filters(const pipeline::PipelineMedia& pm,
                           const settings::SettingsManager& s) {
    if (pm.media.is_empty()) return false;
    if (!pm.player.enabled) return false;
    return !edits::PresetCatalog::embedded().is_filtered(pm.media, pm.player.id, s);
}

inline void apply_preset_edits(pipeline::PipelineMedia& pm,
                               const settings::SettingsManager& s) {
    edits::PresetCatalog::embedded().transform(pm.media, pm.player.id, s);
}

// custom user rules (original: ungive::media::edits::SearchReplacement with
// TextMatcher/RegexMatcher per attribute)
inline void apply_custom_edits(pipeline::PipelineMedia& pm,
                               const settings::SettingsManager& s) {
    const QJsonArray rules = s.custom_edits();
    for (const auto& v : rules) {
        const QJsonObject r = v.toObject();
        if (!r.value("enabled").toBool(true)) continue;
        const QString attribute = r.value("attribute").toString();
        const QString search = r.value("search").toString();
        const QString replace = r.value("replace").toString();
        if (attribute.isEmpty() || search.isEmpty()) continue;
        const bool case_sensitive = r.value("case_sensitive").toBool(false);
        QString* target = nullptr;
        if (attribute == "title") target = &pm.media.title;
        else if (attribute == "artist") target = &pm.media.artist;
        else if (attribute == "album") target = &pm.media.album;
        else if (attribute == "album_artist") target = &pm.media.album_artist;
        if (!target) continue;
        const QRegularExpression::PatternOptions opts =
            case_sensitive ? QRegularExpression::NoPatternOption
                           : QRegularExpression::CaseInsensitiveOption;
        QRegularExpression re(search, opts);
        if (!re.isValid()) continue;
        target->replace(re, replace);   // empty replacement removes the match
    }
}

class Pipeline : public QObject {
    Q_OBJECT
public:
    explicit Pipeline(QObject* parent = nullptr) : QObject(parent) {}
    using Consumer = std::function<void(const pipeline::PipelineMedia&)>;
    using Amender = std::function<void(const media::Media&,
                                       std::function<void(std::optional<api::music::AlbumInfo>)>)>;

    void set_consumer(Consumer c) { consumer_ = std::move(c); }
    void set_amender(Amender a) { amender_ = std::move(a); }
    void set_settings(const settings::SettingsManager* s) { settings_ = s; }

public slots:
    // Application::on_source_detected analog
    void on_media_updated(const media::PlayerInfo& player, const media::Media& media) {
        if (!settings_) return;
        PipelineMedia pm{player, media, {}};
        if (!passes_filters(pm, *settings_)) return;
        apply_preset_edits(pm, *settings_);
        apply_custom_edits(pm, *settings_);
        const Consumer consumer = consumer_;
        if (!consumer) return;
        const quint64 gen = ++generation_;
        // MusicApiAmender stage: fetch cover/album link (async)
        if (amender_ && (!media.artist.isEmpty() || !media.title.isEmpty())) {
            const media::Media edited = pm.media;
            auto shared = std::make_shared<PipelineMedia>(std::move(pm));
            QPointer<Pipeline> self(this);
            amender_(edited, [self, shared, consumer, gen](std::optional<api::music::AlbumInfo> info) {
                // Drop results for a superseded media update or a dead pipeline.
                if (!self || self->generation_ != gen) return;
                shared->album = std::move(info);
                consumer(*shared);
            });
        } else {
            consumer(pm);
        }
    }

private:
    Consumer consumer_;
    Amender amender_;
    const settings::SettingsManager* settings_ = nullptr;
    quint64 generation_ = 0;
};

} // namespace pipeline
