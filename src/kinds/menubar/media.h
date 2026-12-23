// Now playing, from Windows' global media transport controls (GSMTC). Replaces media.ps1: same JSON the pages already understand.
// {none:true} or {none:false,title,artist,album,playing,pos,dur,upd,app,art}  (pos/dur seconds, upd unix ms of the last timeline update, art a small JPEG data URL)
#pragma once
#include "env.h"

namespace dgn::s3 {
struct IMediaBackend {
  virtual ~IMediaBackend() = default;
  virtual void start() = 0;
  virtual void stop() = 0;
  virtual bool pop(Json& out) = 0;               // next state line produced by the worker (main thread polls)
  virtual void command(const std::string& c) = 0;  // playpause | next | prev
};
IMediaBackend& RealMedia();
}
