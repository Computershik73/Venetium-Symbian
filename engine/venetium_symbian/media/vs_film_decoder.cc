// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/media/vs_film_decoder.h"

#include <algorithm>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/task/bind_post_task.h"
#include "base/threading/simple_thread.h"
#include "base/time/time.h"
#include "media/base/decoder_buffer.h"
#include "media/base/video_decoder_config.h"
#include "media/base/video_frame.h"
#include "media/base/video_frame_pool.h"
#include "venetium_symbian/media/vs_film_copy.h"
#include "venetium_symbian/media/vs_film_stock.h"
#include "venetium_symbian/media/vs_h264_order.h"
#include "venetium_symbian/shell/vs_app.h"
#include "venetium_symbian/shell/vs_film_pixels.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace venetium {

namespace {

// (How long nothing may come before what is left is taken to be lost: the last
// picture of a film stays in this decoder until another comes.)
// How many pictures it may have that did not come out: it takes a whole film at once,
// and each that comes out is 350 KB that nobody waits for yet.
constexpr int kAhead = 8;
constexpr size_t kMostKept = 400;
constexpr base::TimeDelta kLast = base::Milliseconds(250);

int NumberOf(media::VideoCodecProfile profile) {
  switch (profile) {
    case media::H264PROFILE_BASELINE:
      return 66;
    case media::H264PROFILE_MAIN:
      return 77;
    case media::H264PROFILE_HIGH:
      return 100;
    default:
      return 0;
  }
}

}  // namespace

// The thread with the phone's decoder. What it is asked for is in a list; what it
// answers goes to the media thread.
//
// There is one decoder for all films, and it takes 1.5 s and a third of the graphics
// chip's memory: it is opened when a film is to be seen, not for each one a page has,
// and goes from a film that rests to one that plays. One that has lost it feeds it
// again from the last key picture, without showing what was seen.
class FilmDecoder::Worker : public base::DelegateSimpleThread::Delegate {
 public:
  Worker(scoped_refptr<base::SequencedTaskRunner> media, const media::VideoDecoderConfig& config, const OutputCB& output_cb)
      : media_(std::move(media)), config_(config), output_cb_(output_cb), news_(&lock_), thread_(this, "VsFilm", base::SimpleThread::Options(base::ThreadType::kPresentation)) {
    thread_.Start();
  }
  ~Worker() override {
    {
      base::AutoLock hold(lock_);
      end_ = true;
      WakeLocked();
    }
    thread_.Join();
  }

  void Add(scoped_refptr<media::DecoderBuffer> buffer, DecodeCB decode_cb) {
    base::AutoLock hold(lock_);
    wanted_.push_back({std::move(buffer), std::move(decode_cb)});
    WakeLocked();
  }
  void Reset(base::OnceClosure closure) {
    base::AutoLock hold(lock_);
    reset_ = std::move(closure);
    WakeLocked();
  }

 private:
  struct Wanted {
    scoped_refptr<media::DecoderBuffer> buffer;
    DecodeCB decode_cb;
  };
  struct Owner {
    base::Lock lock;
    base::ConditionVariable changed{&lock};
    raw_ptr<Worker> worker = nullptr;
  };
  static Owner& TheOwner() {
    static base::NoDestructor<Owner> owner;
    return *owner;
  }

  void WakeLocked() EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    if (number_ > 0) {
      vs_syscall(VS_APP_film_wake, number_, 0, 0, 0, 0, 0);
    }
    news_.Signal();
  }
  void Answer(DecodeCB decode_cb, media::DecoderStatus status) {
    media_->PostTask(FROM_HERE, base::BindOnce(std::move(decode_cb), std::move(status)));
  }

  // The phone's decoder for this film: from another one, if that has it.
  bool Open(const media::DecoderBuffer& first) {
    const base::TimeTicks began = base::TimeTicks::Now();
    {
      Owner& owner = TheOwner();
      base::AutoLock hold(owner.lock);
      while (owner.worker && base::TimeTicks::Now() - began < base::Seconds(5)) {
        {
          base::AutoLock its(owner.worker->lock_);
          owner.worker->give_ = true;
          owner.worker->WakeLocked();
        }
        owner.changed.TimedWait(base::Milliseconds(300));
      }
      if (owner.worker) {
        return false;
      }
      owner.worker = this;
    }
    struct Wish {
      VsFilm film;
      long number;
    } wish = {{config_.coded_size().width(), config_.coded_size().height(), NumberOf(config_.profile()), static_cast<int>(config_.level())}, 0};
    base::span<const uint8_t> data = first;
    wish.film.first = data.data();
    wish.film.first_size = static_cast<int>(data.size());
    auto open = [](void* what) {
      Wish* wish = static_cast<Wish*>(what);
      wish->number = vs_syscall(VS_APP_film_open, reinterpret_cast<long>(&wish->film), 0, 0, 0, 0, 0);
    };
    open(&wish);
    auto with_room = g_with_room.load();
    if (wish.number <= 0 && with_room) {
      with_room(open, &wish);
    }
    LOG(WARNING) << "vs: film " << config_.coded_size().ToString() << ", profile " << wish.film.profile << ", level " << wish.film.level
                 << ": by the phone: " << wish.number << ", after " << (base::TimeTicks::Now() - began).InMilliseconds() << " ms";
    if (wish.number <= 0) {
      LetGo();
      return false;
    }
    base::AutoLock hold(lock_);
    give_ = false;
    number_ = wish.number;
    given_.clear();
    return true;
  }
  void LetGo() {
    Owner& owner = TheOwner();
    base::AutoLock hold(owner.lock);
    if (owner.worker == this) {
      owner.worker = nullptr;
      owner.changed.Broadcast();
    }
  }
  void Close() {
    long number;
    {
      base::AutoLock hold(lock_);
      number = std::exchange(number_, 0);
      give_ = false;
    }
    if (number > 0) {
      vs_syscall(VS_APP_film_close, number, 0, 0, 0, 0, 0);
      LetGo();
    }
  }

  // -> 1: it took it; 0: it has no room now; less: an error. |anew|: a key picture may be
  // answered with -11, to begin anew with it.
  long Put(long number, const media::DecoderBuffer& buffer, bool anew = false) {
    const base::TimeTicks began = base::TimeTicks::Now();
    base::span<const uint8_t> data = buffer;
    const int64_t time = buffer.timestamp().InMicroseconds();
    const long put = vs_syscall(VS_APP_film_put, number, reinterpret_cast<long>(data.data()),
                                static_cast<long>(data.size()) | (anew && buffer.is_key_frame() ? VS_FILM_KEY : 0),
                                static_cast<long>(time), static_cast<long>(time >> 32), 0);
    if (put > 0) {
      given_.push_back(buffer.timestamp());
    }
    putting_ += base::TimeTicks::Now() - began;
    return put;
  }

  void Run() override {
    std::optional<Wanted> now;       // the one that is given to it
    std::deque<scoped_refptr<media::DecoderBuffer>> again;  // before that: what it had before it was lost
    bool failed = false;
    base::TimeTicks last_news = base::TimeTicks::Now();
    for (;;) {
      base::OnceClosure reset;
      std::deque<Wanted> dropped;
      long number;
      bool give, fresh = false;
      {
        base::AutoLock hold(lock_);
        if (end_) {
          break;
        }
        if (reset_) {
          reset = std::move(reset_);
          dropped.swap(wanted_);
        } else if (!now && !wanted_.empty()) {
          now = std::move(wanted_.front());
          wanted_.pop_front();
          last_news = base::TimeTicks::Now();
          fresh = true;
        } else if (!now && number_ <= 0) {
          news_.TimedWait(base::Seconds(10));
          continue;
        }
        number = number_;
        // (Not while it is being fed: a film that plays keeps it.)
        give = give_ && !now;
      }
      if (fresh && now->buffer->is_key_frame() && !now->buffer->end_of_stream()) {
        now->buffer = WithoutOrder(std::move(now->buffer));
      }
      if (reset) {
        if (now) {
          Answer(std::move(now->decode_cb), media::DecoderStatus::Codes::kAborted);
          now.reset();
        }
        for (Wanted& one : dropped) {
          Answer(std::move(one.decode_cb), media::DecoderStatus::Codes::kAborted);
        }
        // (The decoder goes on as it is: what comes next begins with a key picture, and
        // what it still has is known by its time.)
        given_.clear();
        since_key_.clear();
        again.clear();
        early_.clear();
        pushed_ = false;
        seen_ = base::TimeDelta::Min();
        media_->PostTask(FROM_HERE, std::move(reset));
        continue;
      }
      if (give) {
        LOG(WARNING) << "vs: film: another one has the decoder now";
        Close();
        continue;
      }
      if (now && number <= 0 && !failed && !now->buffer->end_of_stream()) {
        failed = !Open(since_key_.empty() ? *now->buffer : *since_key_.front());
        again.assign(since_key_.begin(), since_key_.end());
        early_.clear();
        pushed_ = false;
        base::AutoLock hold(lock_);
        number = number_;
      }
      again_ = again.size();
      bool news = number > 0 && Take(number, &failed);
      const bool room = given_.size() < static_cast<size_t>(kAhead + order_);
      if (now && number > 0 && !failed && room && !again.empty()) {
        const long put = Put(number, *again.front());
        if (put > 0) {
          again.pop_front();
          continue;
        }
        failed |= put < 0;
      } else if (now && number > 0 && !failed && room && again.empty() && !now->buffer->end_of_stream()) {
        const long put = Put(number, *now->buffer, true);
        if (put == -11) {
          // (EAGAIN: the phone was turned. It begins anew with this one.)
          Close();
          since_key_.clear();
          continue;
        }
        if (put > 0) {
          if (now->buffer->is_key_frame()) {
            since_key_.clear();
          }
          since_key_.push_back(now->buffer);
          // (A film with hardly any key pictures: then it goes on from where it is.)
          if (since_key_.size() > kMostKept) {
            since_key_.clear();
          }
          Answer(std::move(now->decode_cb), media::DecoderStatus::Codes::kOk);
          now.reset();
          news = true;
        }
        failed |= put < 0;
      }
      if (news) {
        last_news = base::TimeTicks::Now();
      }
      if (now && now->buffer->end_of_stream() && number > 0 && !failed && !pushed_ && !given_.empty() && !since_key_.empty()) {
        // (The last picture stays inside until another comes: the same once more.)
        const long put = Put(number, *since_key_.back());
        failed |= put < 0;
        if (put > 0) {
          pushed_ = true;
          given_.pop_back();
          last_news = base::TimeTicks::Now();
          continue;
        }
      }
      if (now && now->buffer->end_of_stream() &&
          (failed || number <= 0 || given_.empty() || base::TimeTicks::Now() - last_news > kLast)) {
        Show(0);
        Answer(std::move(now->decode_cb), failed ? media::DecoderStatus::Codes::kFailed : media::DecoderStatus::Codes::kOk);
        now.reset();
        continue;
      }
      if (now && failed) {
        Answer(std::move(now->decode_cb), media::DecoderStatus::Codes::kFailed);
        now.reset();
        continue;
      }
      if (!news && number > 0) {
        const base::TimeTicks began = base::TimeTicks::Now();
        const long waited = vs_syscall(VS_APP_film_wait, number, now ? 50 : 500, 0, 0, 0, 0);
        (now ? full_ : idle_) += base::TimeTicks::Now() - began;
        if (waited < 0) {
          failed = true;
          Close();
        }
      }
    }
    Close();
    if (now) {
      Answer(std::move(now->decode_cb), media::DecoderStatus::Codes::kAborted);
    }
    base::AutoLock hold(lock_);
    for (Wanted& one : wanted_) {
      Answer(std::move(one.decode_cb), media::DecoderStatus::Codes::kAborted);
    }
    wanted_.clear();
  }

  // A key picture with what comes before it, changed (vs_h264_order.h).
  scoped_refptr<media::DecoderBuffer> WithoutOrder(scoped_refptr<media::DecoderBuffer> buffer) {
    base::span<const uint8_t> data = *buffer;
    std::vector<uint8_t> bytes(data.begin(), data.end());
    const int order = H264Order::Change(bytes);
    if (order < 0) {
      return buffer;
    }
    order_ = order;
    scoped_refptr<media::DecoderBuffer> changed = media::DecoderBuffer::CopyFrom(bytes);
    changed->set_timestamp(buffer->timestamp());
    changed->set_duration(buffer->duration());
    changed->set_is_key_frame(true);
    return changed;
  }

  // Those that no earlier one can come after, in their order: all but |keep|.
  void Show(int keep) {
    while (early_.size() > static_cast<size_t>(keep)) {
      auto first = std::ranges::min_element(early_, {}, [](const auto& frame) { return frame->timestamp(); });
      seen_ = (*first)->timestamp();
      media_->PostTask(FROM_HERE, base::BindOnce(output_cb_, std::move(*first)));
      early_.erase(first);
    }
  }

  // The pictures there are, copied: the decoder has only a few.
  bool Take(long number, bool* failed) {
    bool any = false;
    VsPicture picture = {};
    long got = 0;
    while ((got = vs_syscall(VS_APP_film_get, number, reinterpret_cast<long>(&picture), 0, 0, 0, 0)) > 0) {
      any = true;
      const base::TimeDelta time = base::Microseconds(picture.time_us);
      // (They come as they were given. One that is not among them is from before a
      // seek, or the last one's second.)
      const auto one = std::ranges::find(given_, time);
      if (one == given_.end()) {
        continue;
      }
      given_.erase(given_.begin(), one + 1);
      if (time <= seen_) {
        // (Seen already, before the decoder was lost; or the film has more of them out of
        // order than it says.)
        if (again_ == 0) {
          order_ = std::min(order_ + 1, 4);
        }
        continue;
      }
      // (No larger than the screen: there is less to copy then, and to have in the chip.)
      if (FilmStock::IsLittle() && (++passed_ & 1)) {
        continue;
      }
      // (By the decoder itself, if it can.)
      const FilmCopy::Less less = picture.smaller ? FilmCopy::kWhole : FilmCopy::LessFor(picture.width);
      const gfx::Size size(FilmCopy::Size(picture.width, less), FilmCopy::Size(picture.height, less));
      const gfx::Rect whole = config_.visible_rect();
      gfx::Rect seen(FilmCopy::Size(whole.x(), less), FilmCopy::Size(whole.y(), less), FilmCopy::Size(whole.width(), less),
                     FilmCopy::Size(whole.height(), less));
      if (picture.smaller) {
        seen = gfx::Rect(size);
      }
      seen.Intersect(gfx::Rect(size));
      scoped_refptr<media::VideoFrame> frame =
          pool_.CreateFrame(media::PIXEL_FORMAT_I420, size, seen, config_.natural_size(), time);
      if (!frame) {
        *failed = true;
        return true;
      }
      const base::TimeTicks began = base::TimeTicks::Now();
      for (int i = 0; i < 3; ++i) {
        const auto plane = static_cast<media::VideoFrame::Plane>(i);
        const int by = i ? 2 : 1;
        UNSAFE_TODO(copy_.Plane(picture.planes[i], picture.strides[i], (picture.width + by - 1) / by, (picture.height + by - 1) / by,
                                frame->writable_data(plane), frame->stride(plane), (size.width() + by - 1) / by,
                                (size.height() + by - 1) / by, less));
      }
      copying_ += base::TimeTicks::Now() - began;
      frame->set_color_space(config_.color_space_info().ToGfxColorSpace());
      if (++pictures_ % 250 == 0) {
        LOG(WARNING) << "vs: film: 250 pictures in " << (base::TimeTicks::Now() - told_).InMilliseconds() << " ms: giving "
                     << putting_.InMilliseconds() << ", copying " << copying_.InMilliseconds() << ", waiting for the decoder "
                     << full_.InMilliseconds() << ", for the film " << idle_.InMilliseconds() << "; kept " << g_film_times.kept.exchange(0)
                     << " in " << g_film_times.kept_us.exchange(0) / 1000 << ", drawn " << g_film_times.drawn.exchange(0) << " in "
                     << g_film_times.drawn_us.exchange(0) / 1000 << " (" << g_film_times.drawn_cpu_us.exchange(0) / 1000 << " of the processor)";
        const int frames = std::max(g_film_times.frames.exchange(0), 1);
        LOG(WARNING) << "vs: film: " << frames << " frames; the chip draws one in " << g_film_times.chip_us.exchange(0) / frames
                     << " us, of " << g_film_times.pixels.exchange(0) / frames << " thousand pixels; it was waited for "
                     << g_film_times.sent_us.exchange(0) / 1000 << " ms before a picture was there";
        g_film_times.tell_frame = true;
        told_ = base::TimeTicks::Now();
        putting_ = copying_ = full_ = idle_ = base::TimeDelta();
      }
      early_.push_back(std::move(frame));
      Show(order_);
    }
    *failed |= got < 0;
    return any;
  }

  const scoped_refptr<base::SequencedTaskRunner> media_;
  const media::VideoDecoderConfig config_;
  const OutputCB output_cb_;
  base::Lock lock_;
  base::ConditionVariable news_;  // while there is no decoder to wait in
  std::deque<Wanted> wanted_ GUARDED_BY(lock_);
  base::OnceClosure reset_ GUARDED_BY(lock_);
  bool end_ GUARDED_BY(lock_) = false;
  bool give_ GUARDED_BY(lock_) = false;  // another film wants it
  long number_ GUARDED_BY(lock_) = 0;    // 0: this one has not got it
  std::deque<base::TimeDelta> given_;  // what it has: their times, in the order they were given
  int pictures_ = 0;
  // Of the film since its last key picture; and until when it was shown.
  std::deque<scoped_refptr<media::DecoderBuffer>> since_key_;
  base::TimeDelta seen_ = base::TimeDelta::Min();
  // As they were decoded, not to be seen yet; and how many of them there can be.
  std::vector<scoped_refptr<media::VideoFrame>> early_;
  int order_ = 0;
  bool pushed_ = false;
  size_t again_ = 0;  // how many it is given once more
  base::TimeDelta copying_, putting_, full_, idle_;
  base::TimeTicks told_ = base::TimeTicks::Now();
  media::VideoFramePool pool_;
  FilmCopy copy_;
  int passed_ = 0;  // (vs_film_stock.h)
  base::DelegateSimpleThread thread_;  // (the last: it uses all of them)
};

FilmDecoder::FilmDecoder(scoped_refptr<base::SequencedTaskRunner> task_runner) : task_runner_(std::move(task_runner)) {}

FilmDecoder::~FilmDecoder() {
  End();
}

void FilmDecoder::End() {
  // (What it still answers is not for us any more.)
  weak_.InvalidateWeakPtrs();
  worker_.reset();
}

media::VideoDecoderType FilmDecoder::GetDecoderType() const {
  return media::VideoDecoderType::kTesting;
}

void FilmDecoder::Initialize(const media::VideoDecoderConfig& config, bool low_delay, media::CdmContext* cdm_context, InitCB init_cb,
                             const OutputCB& output_cb, const media::WaitingCB& waiting_cb) {
  End();
  if (!config.IsValidConfig() || config.is_encrypted() || config.codec() != media::VideoCodec::kH264 || !NumberOf(config.profile())) {
    std::move(init_cb).Run(media::DecoderStatus::Codes::kUnsupportedConfig);
    return;
  }
  // (Each answer by way of a weak pointer: a decoder that went away has none.)
  worker_ = std::make_unique<Worker>(
      task_runner_, config,
      base::BindRepeating([](base::WeakPtr<FilmDecoder> self, const OutputCB& output_cb, scoped_refptr<media::VideoFrame> frame) {
        if (self) {
          output_cb.Run(std::move(frame));
        }
      }, weak_.GetWeakPtr(), output_cb));
  // (Opened with the first part of the film. If the phone will not have it then, the
  // film goes to the next decoder.)
  std::move(init_cb).Run(media::DecoderStatus::Codes::kOk);
}

void FilmDecoder::Decode(scoped_refptr<media::DecoderBuffer> buffer, DecodeCB decode_cb) {
  worker_->Add(std::move(buffer), base::BindOnce([](base::WeakPtr<FilmDecoder> self, DecodeCB decode_cb, media::DecoderStatus status) {
                                    if (self) {
                                      std::move(decode_cb).Run(std::move(status));
                                    }
                                  }, weak_.GetWeakPtr(), std::move(decode_cb)));
}

void FilmDecoder::Reset(base::OnceClosure closure) {
  worker_->Reset(base::BindOnce([](base::WeakPtr<FilmDecoder> self, base::OnceClosure closure) {
                   if (self) {
                     std::move(closure).Run();
                   }
                 }, weak_.GetWeakPtr(), std::move(closure)));
}

}  // namespace venetium
