// ungive::media::edits — data-driven metadata edit engine.
//
// The exact preset catalog extracted from the original binary (raw filters,
// repair replacements, recommended and optional replacements, constants and
// examples) ships as `:/presets/preset-filters.json`. This file parses that
// JSON and applies it the way the original's edits pipeline does:
//
//   RawFilter    match all attributes → reject the media
//   Repair       match (named groups) → update attributes with $group refs
//   Recommended  search regex per attribute → replace
//   Optional     same as Recommended, off by default
//
// Attributes: title, artist, album, album_artist.
// Match rule: "" means "attribute is empty"; any other pattern is a regex
// matched against the attribute value (case sensitivity from the rule or the
// preset default). Player-specific edits only run for the matching player id;
// platform-specific edits only on that platform.
#pragma once

#include "media.h"
#include "settings.h"

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSysInfo>
#include <QVector>

namespace edits {

enum class Kind { RawFilter, Repair, Recommended, Optional };

inline QString platform_name() {
#if defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#else
    return QStringLiteral("linux");
#endif
}

inline const QStringList& attribute_names() {
    static const QStringList names = {"title", "artist", "album", "album_artist"};
    return names;
}

inline QString get_attribute(const media::Media& m, const QString& attr) {
    if (attr == "title") return m.title;
    if (attr == "artist") return m.artist;
    if (attr == "album") return m.album;
    if (attr == "album_artist") return m.album_artist;
    return QString();
}

inline void set_attribute(media::Media& m, const QString& attr, const QString& value) {
    if (attr == "title") m.title = value;
    else if (attr == "artist") m.artist = value;
    else if (attr == "album") m.album = value;
    else if (attr == "album_artist") m.album_artist = value;
}

inline bool player_matches(const QString& preset_player, const QString& player_id) {
    if (preset_player.isEmpty()) return true;
    auto norm = [](QString s) {
        s = s.toLower();
        s.remove(QRegularExpression("[^a-z0-9]"));
        return s;
    };
    const QString want = norm(preset_player);
    const QString have = norm(player_id);
    if (want.isEmpty()) return true;
    return have.contains(want);
}

// A set of attribute conditions that must all match (AND).
struct MatchRule {
    // pattern().isEmpty() encodes the JSON empty-string matcher: attribute == ""
    QVector<QPair<QString, QRegularExpression>> patterns;

    bool matches(const media::Media& m, QHash<QString, QString>* captures = nullptr) const {
        bool all = true;
        for (const auto& [attr, re] : patterns) {
            const QString value = get_attribute(m, attr);
            if (re.pattern().isEmpty()) {
                if (!value.isEmpty()) {
                    all = false;
                    if (!captures) return false;
                }
                continue;
            }
            const QRegularExpressionMatch match = re.match(value);
            if (!match.hasMatch()) {
                all = false;
                if (!captures) return false;
                continue;
            }
            if (captures) {
                for (const QString& name : re.namedCaptureGroups()) {
                    if (!name.isEmpty() && match.hasCaptured(name))
                        captures->insert(name, match.captured(name));
                }
            }
        }
        return all;
    }
};

struct Edit {
    Kind kind = Kind::RawFilter;
    QString id;
    QString name;
    QString description;
    QString player;     // preset player namespace ("" = any)
    QString platform;   // "" = all, otherwise "windows"/"macos"/"linux"
    MatchRule match;                // RawFilter + Repair
    QHash<QString, QString> update; // Repair: attribute → template with $group refs
    MatchRule search;               // Recommended/Optional: attribute → regex
    QHash<QString, QString> replace;// Recommended/Optional: attribute → replacement
    QJsonObject example;

    bool applies_to(const QString& player_id, const QString& platform_id) const {
        if (!platform.isEmpty() && platform != platform_id) return false;
        return player_matches(player, player_id);
    }
};

inline QString substitute_groups(const QString& tmpl, const QHash<QString, QString>& captures) {
    QString out;
    out.reserve(tmpl.size());
    for (int i = 0; i < tmpl.size(); ++i) {
        const QChar c = tmpl.at(i);
        if (c != '$' || i + 1 >= tmpl.size()) {
            out += c;
            continue;
        }
        if (tmpl.at(i + 1) == '$') {   // $$ → literal $
            out += '$';
            ++i;
            continue;
        }
        QString name;
        int next = i + 1;
        if (tmpl.at(next) == '{') {
            const int close = tmpl.indexOf('}', next + 1);
            if (close > 0) {
                name = tmpl.mid(next + 1, close - next - 1);
                next = close;
            }
        } else {
            int k = next;
            while (k < tmpl.size()
                   && (tmpl.at(k).isLetterOrNumber() || tmpl.at(k) == '_')) ++k;
            if (k > next) name = tmpl.mid(next, k - next);
            next = k - 1;
        }
        if (name.isEmpty()) {
            out += c;
            continue;
        }
        // A referenced group that did not participate replaces with empty text.
        out += captures.value(name);
        i = next;
    }
    return out;
}

class PresetCatalog {
public:
    static const PresetCatalog& embedded() {
        static const PresetCatalog catalog = from_json(read_embedded());
        return catalog;
    }

    static QByteArray read_embedded() {
        QFile f(QStringLiteral(":/presets/preset-filters.json"));
        if (!f.open(QIODevice::ReadOnly)) return {};
        return f.readAll();
    }

    static PresetCatalog from_json(const QByteArray& data, QString* error = nullptr) {
        PresetCatalog catalog;
        const QJsonDocument doc = QJsonDocument::fromJson(data);
        if (!doc.isObject()) {
            if (error) *error = QStringLiteral("preset JSON root is not an object");
            return catalog;
        }
        const QJsonObject root = doc.object();
        QHash<QString, QString> constants;
        const QJsonObject cobj = root.value("constants").toObject();
        for (auto it = cobj.begin(); it != cobj.end(); ++it)
            constants.insert(it.key(), it.value().toString());
        const bool default_case = root.value("meta").toObject().value("defaults").toObject()
                                      .value("match_case_sensitive").toBool(true);

        auto expand = [&constants](QString pattern) {
            for (auto it = constants.begin(); it != constants.end(); ++it)
                pattern.replace("@" + it.key() + "@", it.value());
            return pattern;
        };
        auto compile = [&](const QJsonValue& value, QRegularExpression& out) {
            QString pattern;
            bool case_sensitive = default_case;
            if (value.isString()) {
                pattern = value.toString();
            } else if (value.isObject()) {
                const QJsonObject o = value.toObject();
                pattern = o.value("pattern").toString();
                if (o.contains("case_sensitive"))
                    case_sensitive = o.value("case_sensitive").toBool(default_case);
            } else {
                return false;
            }
            pattern = expand(pattern);
            QRegularExpression::PatternOptions opts = QRegularExpression::NoPatternOption;
            if (!case_sensitive) opts |= QRegularExpression::CaseInsensitiveOption;
            out = QRegularExpression(pattern, opts);
            if (!pattern.isEmpty() && !out.isValid()) {
                if (error) *error = "invalid regex: " + pattern + " (" + out.errorString() + ")";
                return false;
            }
            return true;
        };
        auto parse_rule = [&](const QJsonObject& obj) {
            MatchRule rule;
            for (auto it = obj.begin(); it != obj.end(); ++it) {
                QRegularExpression re;
                if (!attribute_names().contains(it.key())) continue;
                compile(it.value(), re);
                rule.patterns.append({it.key(), re});
            }
            return rule;
        };
        auto parse_map = [](const QJsonObject& obj) {
            QHash<QString, QString> map;
            for (auto it = obj.begin(); it != obj.end(); ++it)
                map.insert(it.key(), it.value().toString());
            return map;
        };
        auto add_section = [&](const char* key, Kind kind) {
            const QJsonArray arr = root.value(key).toArray();
            for (const auto& v : arr) {
                const QJsonObject o = v.toObject();
                Edit e;
                e.kind = kind;
                e.id = o.value("id").toString();
                e.name = o.value("name").toString();
                e.description = o.value("description").toString();
                e.player = o.value("player").toString();
                e.platform = o.value("platform").toString();
                e.example = o.value("example").toObject();
                if (e.id.isEmpty()) continue;
                if (kind == Kind::RawFilter) {
                    e.match = parse_rule(o.value("match").toObject());
                } else if (kind == Kind::Repair) {
                    const QJsonObject t = o.value("transform").toObject();
                    e.match = parse_rule(t.value("match").toObject());
                    e.update = parse_map(t.value("update").toObject());
                } else {
                    const QJsonObject t = o.value("transform").toObject();
                    e.search = parse_rule(t.value("search").toObject());
                    e.replace = parse_map(t.value("replace").toObject());
                }
                catalog.edits_.append(std::move(e));
            }
        };
        add_section("raw_filters", Kind::RawFilter);
        add_section("repair_replacements", Kind::Repair);
        add_section("recommended_replacements", Kind::Recommended);
        add_section("optional_replacements", Kind::Optional);
        return catalog;
    }

    const QVector<Edit>& edits() const { return edits_; }

    bool is_filtered(const media::Media& m, const QString& player_id,
                     const settings::SettingsManager& s,
                     const QString& platform = platform_name()) const {
        for (const Edit& e : edits_) {
            if (e.kind != Kind::RawFilter) continue;
            if (!is_enabled(s, e)) continue;
            if (!e.applies_to(player_id, platform)) continue;
            if (e.match.matches(m)) return true;
        }
        return false;
    }

    void transform(media::Media& m, const QString& player_id,
                   const settings::SettingsManager& s,
                   const QString& platform = platform_name()) const {
        for (const Edit& e : edits_) {
            if (e.kind == Kind::RawFilter) continue;
            if (!is_enabled(s, e)) continue;
            if (!e.applies_to(player_id, platform)) continue;
            if (e.kind == Kind::Repair) {
                QHash<QString, QString> captures;
                if (!e.match.matches(m, &captures)) continue;
                for (auto it = e.update.begin(); it != e.update.end(); ++it)
                    set_attribute(m, it.key(), substitute_groups(it.value(), captures));
            } else {
                for (const auto& [attr, re] : e.search.patterns) {
                    QString value = get_attribute(m, attr);
                    QString replacement = substitute_groups(e.replace.value(attr), {});
                    if (re.pattern().isEmpty()) {
                        if (value.isEmpty()) set_attribute(m, attr, replacement);
                        continue;
                    }
                    value.replace(re, replacement);
                    set_attribute(m, attr, value);
                }
            }
        }
    }

    static bool is_enabled(const settings::SettingsManager& s, const Edit& e) {
        return s.edit_enabled(e.id, e.kind != Kind::Optional);
    }

private:
    QVector<Edit> edits_;
};

} // namespace edits
