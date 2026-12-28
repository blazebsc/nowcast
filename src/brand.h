// Product identity. Kept in one place so the name, version and links can be
// changed before publishing.
#pragma once

#include <QString>

namespace brand {

inline constexpr auto kName = "Nowcast";
inline constexpr auto kVersion = "0.5.1";
inline constexpr auto kSlug = "nowcast";
inline constexpr auto kTagline = "Broadcast what you're listening to on Discord.";
inline constexpr auto kRepoUrl = "https://github.com/blazebsc/nowcast";
inline constexpr auto kConfigDirName = "nowcast";

inline QString name() { return QString::fromLatin1(kName); }
inline QString version() { return QString::fromLatin1(kVersion); }
inline QString tagline() { return QString::fromLatin1(kTagline); }
inline QString repoUrl() { return QString::fromLatin1(kRepoUrl); }

} // namespace brand
