// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// How much of the film that plays is there already. A film's pictures and its sound take
// two thirds of an ARM11, and leave its page, which has to fetch what comes next, too
// little: the film stood still every half a minute. So while little of it is left every
// second picture is passed over (vs_film_decoder.cc), a sixth of the processor; once there
// is enough again all are shown.

#ifndef VENETIUM_SYMBIAN_MEDIA_VS_FILM_STOCK_H_
#define VENETIUM_SYMBIAN_MEDIA_VS_FILM_STOCK_H_

#include <atomic>

#include "base/time/time.h"

namespace venetium {

class FilmStock {
 public:
  // From the film's demuxer, every second or so.
  static void Tell(base::TimeDelta ahead) {
    static bool little = false;
    little = ahead < (little ? base::Seconds(24) : base::Seconds(16));
    until_ = little ? (base::TimeTicks::Now() + base::Seconds(3)).since_origin().InMilliseconds() : 0;
  }
  static bool IsLittle() { return until_ && base::TimeTicks::Now().since_origin().InMilliseconds() < until_; }

 private:
  static inline std::atomic<int64_t> until_{0};
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_MEDIA_VS_FILM_STOCK_H_
