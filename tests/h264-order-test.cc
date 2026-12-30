// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// engine/venetium_symbian/media/vs_h264_order.h by itself: h264-order-test IN OUT writes
// IN (Annex B) with its parameters changed, and says what they were (tests/h264.sh).
#include <cstdio>
#include <fstream>
#include <iterator>

#include "../engine/venetium_symbian/media/vs_h264_order.h"

int main(int argc, char** argv) {
  if (argc < 3) return 2;
  std::ifstream in(argv[1], std::ios::binary);
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const size_t before = data.size();
  // (Cut anywhere, it must say no and not fall.)
  for (size_t cut = 0; cut < 900 && cut < before; ++cut) {
    std::vector<uint8_t> part(data.begin(), data.begin() + cut);
    venetium::H264Order::Change(part);
  }
  const int order = venetium::H264Order::Change(data);
  std::ofstream(argv[2], std::ios::binary).write(reinterpret_cast<const char*>(data.data()), data.size());
  std::printf("%d\n", order);
}
