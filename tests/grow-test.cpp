// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// Several threads make one file longer at once, each at a place of its own, as
// Blink does with pictures it puts away: what each wrote is to be there. The code
// is host/symbian/port.cpp's own (tests/grow.sh cuts it out), the file a stand-in
// that does as Symbian's: a longer file holds garbage, a large write comes in pieces.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

typedef int TInt; typedef unsigned TUint; typedef uint8_t TUint8; typedef long long vsk_i64;
enum { KErrNone = 0, KMaxTInt = 0x7fffffff, L_EINVAL = 22, L_EFBIG = 27, L_ENOSPC = 28 };
static TInt Min(TInt a, TInt b) { return a < b ? a : b; }
struct TPtrC8 { const TUint8* p; TInt n; TPtrC8(const TUint8* a, TInt b) : p(a), n(b) {} };
struct RFastLock { std::mutex m; TInt CreateLocal() { return 0; } void Wait() { m.lock(); } void Signal() { m.unlock(); } };
struct RFile {
  std::vector<TUint8> data; std::mutex server;
  TInt Size(TInt& n) { std::lock_guard<std::mutex> g(server); n = data.size(); return 0; }
  TInt SetSize(TInt n) { std::lock_guard<std::mutex> g(server); data.resize(n, 0xEE); return 0; }
  TInt Write(TInt at, const TPtrC8& from, TInt n) {
    for (TInt i = 0; i < n; i += 4096) {
      { std::lock_guard<std::mutex> g(server);
        const TInt part = Min(4096, n - i);
        if ((TInt)data.size() < at + i + part) data.resize(at + i + part, 0xEE);
        memcpy(&data[at + i], from.p + i, part); }
      std::this_thread::yield();
    }
    return 0;
  }
};
struct TVsFile { RFile iFile; };
static int VsErrno(TInt r) { return r; }

#include "grow-part.inc"

int main() {
  std::mt19937 random(5);
  int bad = 0, gaps = 0;
  for (int run = 0; run < 400; run++) {
    TVsFile file;
    struct Part { TInt at, size; TUint8 value; };
    std::vector<Part> parts;
    TInt at = 0;
    for (int i = 0; i < 6; i++) {
      const TInt size = 1000 + random() % 60000, gap = i == 3 ? 5000 : 0;  // (one place nobody writes to)
      at += gap;
      parts.push_back({at, size, (TUint8)(i + 1)});
      at += size;
    }
    std::vector<std::thread> threads;
    for (const Part& part : parts) threads.emplace_back([&file, part] {
      std::vector<TUint8> data(part.size, part.value);
      vsk_port_pwrite((intptr_t)&file, data.data(), data.size(), part.at);
    });
    for (auto& t : threads) t.join();
    bool right = true;
    for (const Part& part : parts) for (TInt i = 0; i < part.size; i++) right &= file.iFile.data[part.at + i] == part.value;
    bad += !right;
    for (TInt i = 1; i <= 5000; i++) if (file.iFile.data[parts[3].at - i] != 0) { gaps++; break; }
  }
  printf("grow: of 400 files %d with lost data, %d with garbage\n", bad, gaps);
  return bad || gaps;
}
