// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// A Nokia E7's decoder (Broadcom BCM2727) loses each picture of H.264 that it has to
// keep back until others, decoded later, were shown: of a film with B pictures half of
// them never come, and after a few it stands still. Told that nothing is to be put in
// order (num_reorder_frames 0 in the sequence's parameters) it gives all of them, as
// they were decoded, and whoever asked puts them in order by their times.
// (No Chromium in here: tests/h264-order-test.cc is built by itself.)

#ifndef VENETIUM_SYMBIAN_MEDIA_VS_H264_ORDER_H_
#define VENETIUM_SYMBIAN_MEDIA_VS_H264_ORDER_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace venetium {

class H264Order {
 public:
  using Bytes = std::vector<uint8_t>;

  // |data| (Annex B) with every sequence's parameters changed. -> how many pictures at
  // most come before one that is to be seen earlier; -1: there were no parameters in it,
  // or none that are understood, and |data| is as it was.
  static int Change(Bytes& data) {
    int order = -1;
    Bytes result;
    result.reserve(data.size() + 32);
    size_t from = 0;
    for (size_t at = Find(data, 0); at < data.size();) {
      const size_t begin = at + 3, next = Find(data, begin);
      size_t end = next;
      while (end > begin && data[end - 1] == 0) {
        --end;
      }
      if (begin < end && (data[begin] & 31) == 7) {
        H264Order one;
        Bytes changed;
        if (one.Read(data, begin + 1, end, changed)) {
          order = std::max(order, one.order_);
          result.insert(result.end(), data.begin() + from, data.begin() + begin + 1);
          result.insert(result.end(), changed.begin(), changed.end());
          from = end;
        }
      }
      at = next;
    }
    if (order >= 0) {
      result.insert(result.end(), data.begin() + from, data.end());
      data.swap(result);
    }
    return order;
  }

 private:
  static size_t Find(const Bytes& data, size_t from) {
    for (size_t i = from; i + 2 < data.size(); ++i) {
      if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
        return i;
      }
    }
    return data.size();
  }

  uint32_t U(int count) {
    uint32_t value = 0;
    for (; count > 0; --count) {
      if (at_ >= bits_.size()) {
        wrong_ = true;
        return 0;
      }
      value = value << 1 | (bits_[at_++] ? 1 : 0);
    }
    return value;
  }
  uint32_t Ue() {
    int zeros = 0;
    while (!wrong_ && !U(1)) {
      if (++zeros > 31) {
        wrong_ = true;
      }
    }
    return wrong_ ? 0 : (1u << zeros) - 1 + U(zeros);
  }
  int Se() {
    const uint32_t value = Ue();
    return value & 1 ? static_cast<int>(value / 2 + 1) : -static_cast<int>(value / 2);
  }
  void SkipLists(int count) {
    for (int i = 0; i < count && !wrong_; ++i) {
      if (!U(1)) {
        continue;
      }
      int last = 8, next = 8;
      for (int j = 0; j < (i < 6 ? 16 : 64) && next && !wrong_; ++j) {
        next = (last + Se() + 256) % 256;
        last = next ? next : last;
      }
    }
  }
  void SkipRates() {
    const uint32_t count = Ue() + 1;
    U(8);
    for (uint32_t i = 0; i < count && !wrong_; ++i) {
      Ue();
      Ue();
      U(1);
    }
    U(20);
  }
  void Put(uint32_t value, int count) {
    while (count-- > 0) {
      bits_.push_back(value >> count & 1);
    }
  }
  void PutUe(uint32_t value) {
    int bits = 0;
    while ((value + 1) >> bits > 1) {
      ++bits;
    }
    Put(0, bits);
    Put(value + 1, bits + 1);
  }

  // The parameters without the byte before them; |to|: the same, changed.
  bool Read(const Bytes& data, size_t from, size_t end, Bytes& to) {
    int zeros = 0;
    for (size_t i = from; i < end; ++i) {
      if (zeros >= 2 && data[i] == 3) {
        zeros = 0;
        continue;
      }
      zeros = data[i] ? 0 : zeros + 1;
      for (int bit = 7; bit >= 0; --bit) {
        bits_.push_back(data[i] >> bit & 1);
      }
    }
    const uint32_t profile = U(8);
    U(16);
    Ue();
    for (uint32_t one : {100, 110, 122, 244, 44, 83, 86, 118, 128}) {
      if (profile == one) {
        const uint32_t colors = Ue();
        if (colors == 3) {
          U(1);
        }
        Ue();
        Ue();
        U(1);
        if (U(1)) {
          SkipLists(colors == 3 ? 12 : 8);
        }
        break;
      }
    }
    Ue();
    const uint32_t kind = Ue();
    if (kind == 0) {
      Ue();
    } else if (kind == 1) {
      U(1);
      Se();
      Se();
      const uint32_t count = Ue();
      for (uint32_t i = 0; i < count && !wrong_; ++i) {
        Se();
      }
    }
    const uint32_t references = Ue();
    U(1);
    Ue();
    Ue();
    if (!U(1)) {
      U(1);
    }
    U(1);
    if (U(1)) {
      Ue();
      Ue();
      Ue();
      Ue();
    }
    // What it says itself; else what its kind allows (as FFmpeg begins: with little).
    order_ = profile == 66 || kind == 2 || !references ? 0 : references == 1 ? 1 : 2;
    const size_t flag = at_;
    bool more = U(1);
    if (more) {
      if (U(1) && U(8) == 255) {
        U(32);
      }
      if (U(1)) {
        U(1);
      }
      if (U(1)) {
        U(4);
        if (U(1)) {
          U(24);
        }
      }
      if (U(1)) {
        Ue();
        Ue();
      }
      if (U(1)) {
        U(32);
        U(32);
        U(1);
      }
      const bool first = U(1);
      if (first) {
        SkipRates();
      }
      const bool second = U(1);
      if (second) {
        SkipRates();
      }
      if (first || second) {
        U(1);
      }
      U(1);
      const size_t limits = at_;
      if (U(1)) {
        U(1);
        Ue();
        Ue();
        Ue();
        Ue();
        order_ = static_cast<int>(std::min(Ue(), 16u));
        Ue();
      }
      if (wrong_) {
        return false;
      }
      bits_.resize(limits);
    } else {
      if (wrong_) {
        return false;
      }
      bits_.resize(flag);
      Put(1, 1);
      Put(0, 8);
    }
    Put(3, 2);
    PutUe(2);
    PutUe(1);
    PutUe(16);
    PutUe(16);
    PutUe(0);
    PutUe(std::max(references, 1u));
    Put(1, 1);
    while (bits_.size() % 8) {
      Put(0, 1);
    }
    zeros = 0;
    for (size_t i = 0; i < bits_.size(); i += 8) {
      uint8_t byte = 0;
      for (size_t bit = 0; bit < 8; ++bit) {
        byte = static_cast<uint8_t>(byte << 1 | (bits_[i + bit] ? 1 : 0));
      }
      if (zeros >= 2 && byte <= 3) {
        to.push_back(3);
        zeros = 0;
      }
      to.push_back(byte);
      zeros = byte ? 0 : zeros + 1;
    }
    return true;
  }

  std::vector<bool> bits_;
  size_t at_ = 0;
  bool wrong_ = false;
  int order_ = 0;
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_MEDIA_VS_H264_ORDER_H_
