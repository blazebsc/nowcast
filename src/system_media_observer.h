// media::SystemMediaObserver facade: picks the native media backend for the
// platform (MPRIS on Linux, SMTC on Windows, MediaRemote on macOS).
#pragma once

#include "media.h"

#if defined(Q_OS_WIN)
#include "media_observer_win.h"
#elif defined(Q_OS_MACOS)
#include "media_observer_mac.h"
#else
#include "mpris_observer.h"
#endif
