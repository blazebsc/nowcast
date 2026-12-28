// MPRIS identifier preprocessing from the media-players specification
// (github.com/music-presence/media-players, api/specification.md):
//   org.mpris.MediaPlayer2.<id>  →  <id>
// then strip the captured suffix of the known instance patterns:
//   (\.(i|I)nstance[-_\d]*)  (\.(p|P)layer[\d]*)  (\.mpris[_a-fA-F0-9]+)
//   (\.profile[_a-fA-F0-9]+)  \.GSConnect(\.[^\.\s]+)  \.mpd(\.[^\.\s]+)
#pragma once

#include <QRegularExpression>
#include <QString>

namespace media {

inline QString preprocess_mpris_id(const QString& bus) {
    QString id = bus;
    id.remove(QStringLiteral("org.mpris.MediaPlayer2."));
    static const QRegularExpression grouped(
        QStringLiteral("\\.(?:[iI]nstance[-_\\d]*|[pP]layer\\d*|mpris[_a-fA-F0-9]+|profile[_a-fA-F0-9]+)"));
    id.remove(grouped);
    static const QRegularExpression gsconnect(QStringLiteral("(^|\\.)GSConnect(\\.[^\\.\\s]+)"));
    id.replace(gsconnect, QStringLiteral("\\1GSConnect"));
    static const QRegularExpression mpd(QStringLiteral("(^|\\.)mpd(\\.[^\\.\\s]+)"));
    id.replace(mpd, QStringLiteral("\\1mpd"));
    return id;
}

} // namespace media
