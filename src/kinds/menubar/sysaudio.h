// System audio for the menu bar and the island (port of meter.ps1 + audiodev.ps1): master volume / mute, per-program sessions, output devices, loudness peak.
#pragma once
#include "env.h"

namespace dgn::s3 {
struct IAudio {
  virtual ~IAudio() = default;
  virtual bool vol(double& v, bool& muted) = 0;   // false: no device
  virtual void setVol(double v) = 0;
  virtual void setMute(bool m) = 0;
  virtual Json sessions() = 0;                    // [{path,name,vol,mute,active}] one per program
  virtual void setAppVol(const std::string& key, double v) = 0;
  virtual void setAppMute(const std::string& key, bool m) = 0;
  virtual double peak() = 0;                      // 0..1 loudness of whatever is playing
  virtual Json devices() = 0;                     // [{id,name,def}]
  virtual Json setDevice(const std::string& id) = 0;  // make it the default for every role, returns the new list
};
IAudio& RealAudio();
}
