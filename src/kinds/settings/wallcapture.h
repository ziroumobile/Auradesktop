#pragma once
#include <string>
#include "core/api.h"
namespace dgn {
// One physical-size capture of the desktop region as a JPEG data URL (settings window over a live wallpaper). The caller excludes its own window first.
std::string CaptureDesktopJpegDataUrl(Rect px, int quality = 84);
// Captures ONLY the live wallpaper window (Wallpaper Engine / WorkerW child) covering px — never captures app windows, icons, or widgets. Returns "" if unavailable or blank.
std::string CaptureWallpaperJpegDataUrl(Rect px, int quality = 88);
std::string Base64(const unsigned char* d, size_t n);
}
