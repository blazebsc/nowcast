// Translation loading — the original embeds its translations (":/translations");
// here the 35 compiled languages from music-presence/translations (MIT) are
// embedded at :/i18n. Contexts match the original (e.g. "SettingsWindow"), so
// the shipped translations apply to strings copied verbatim from them.
#pragma once

#include <QTranslator>
#include <QCoreApplication>
#include <QLocale>
#include <QDir>
#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(logApp)

namespace ui {

class TranslationService {
public:
    explicit TranslationService() {
        for (const QString& lang : available_languages()) {
            const QLocale loc = QLocale(lang);
            const QString name = QLocale::languageToString(loc.language());
            const QString native = loc.nativeLanguageName();
            languages_.append({lang, native.isEmpty() ? name : native});
        }
        std::sort(languages_.begin(), languages_.end(),
                  [](const auto& a, const auto& b) { return a.native < b.native; });
    }

    struct Language {
        QString code;    // "de", "pt-BR"
        QString native;  // "Deutsch"
    };

    const QVector<Language>& languages() const { return languages_; }

    // apply for code ("system" or a code from available_languages())
    void apply(const QString& code) {
        if (translator_) {
            QCoreApplication::removeTranslator(translator_.get());
            translator_.reset();
        }
        QString lang = code;
        if (lang == "system" || lang.isEmpty())
            lang = QLocale::system().name().section('_', 0, 0);
        auto t = std::make_unique<QTranslator>();
        // exact match first (pt-BR), then base language (pt)
        if (t->load(":/i18n/" + lang + ".qm")
            || t->load(":/i18n/" + lang.section('-', 0, 0) + ".qm")) {
            translator_ = std::move(t);
            QCoreApplication::installTranslator(translator_.get());
            qCInfo(logApp) << "Language applied:" << lang;
        } else {
            qCInfo(logApp) << "No translation for" << lang << "- using English";
        }
    }

    static QStringList available_languages() {
        QDir dir(":/i18n");
        QStringList out;
        for (const QString& f : dir.entryList({"*.qm"}))
            out.append(f.chopped(3));
        return out;
    }

private:
    std::unique_ptr<QTranslator> translator_;
    QVector<Language> languages_;
};

} // namespace ui
