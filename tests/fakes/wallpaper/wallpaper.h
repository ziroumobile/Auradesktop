// TEST FAKE of step 4's src/wallpaper/wallpaper.h (assumed shape: a singleton service with these two calls).
#pragma once
#include <cstdint>
#include <string>
namespace dgn {
class WallpaperService {
 public:
  static WallpaperService& Instance();
  std::string GetPictureDataUrl(int64_t displayId, int widthPx);   // data:image/jpeg;base64,... of the wallpaper as painted on the display
  bool LiveWallpaperActive();                                      // Wallpaper Engine or another video / scene wallpaper is running
};
}
