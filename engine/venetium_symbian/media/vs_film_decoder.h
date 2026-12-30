// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// H.264 by the phone's own decoder: up to 1280 x 720 at 30 pictures a second on a
// BCM2727 (N8, E7), where its processor alone would manage a stamp. The decoder
// lives in a thread of its own, which waits in the phone's calls.
#ifndef VENETIUM_SYMBIAN_MEDIA_VS_FILM_DECODER_H_
#define VENETIUM_SYMBIAN_MEDIA_VS_FILM_DECODER_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "media/base/video_decoder.h"

namespace venetium {

class FilmDecoder : public media::VideoDecoder {
 public:
  explicit FilmDecoder(scoped_refptr<base::SequencedTaskRunner> task_runner);
  ~FilmDecoder() override;

  // media::VideoDecoder:
  media::VideoDecoderType GetDecoderType() const override;
  bool IsPlatformDecoder() const override { return true; }
  void Initialize(const media::VideoDecoderConfig& config, bool low_delay, media::CdmContext* cdm_context, InitCB init_cb,
                  const OutputCB& output_cb, const media::WaitingCB& waiting_cb) override;
  void Decode(scoped_refptr<media::DecoderBuffer> buffer, DecodeCB decode_cb) override;
  void Reset(base::OnceClosure closure) override;
  bool NeedsBitstreamConversion() const override { return true; }
  int GetMaxDecodeRequests() const override { return 4; }

 private:
  class Worker;
  void End();

  const scoped_refptr<base::SequencedTaskRunner> task_runner_;
  std::unique_ptr<Worker> worker_;
  base::WeakPtrFactory<FilmDecoder> weak_{this};
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_MEDIA_VS_FILM_DECODER_H_
