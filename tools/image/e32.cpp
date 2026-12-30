// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The engine's ELF image (libc/image.ld) -> a DLL as Symbian's loader has them
// (E32Image), its code compressed page by page, so that the phone can read any
// page of it alone. The SDK's elf2e32 wants an ELF file as armlink or sbs'
// ld made it; this one takes what lld makes of a hundred megabytes.
//
//   e32 make IMAGE.elf OUT.dll UID3 [none|bytepair]
//   e32 show FILE          the header, and whether all of it unpacks
//   e32 check IMAGE.elf OUT.dll   loads both, apart, and compares every byte

#include <elf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

typedef std::vector<uint8_t> Bytes;
static void Die(const char* f, unsigned a = 0, unsigned b = 0) { fprintf(stderr, "e32: "); fprintf(stderr, f, a, b); fprintf(stderr, "\n"); exit(1); }
static Bytes ReadFile(const char* p) { FILE* f = fopen(p, "rb"); if (!f) Die("cannot read the file"); Bytes b; fseek(f, 0, SEEK_END); b.resize(ftell(f)); rewind(f); if (fread(b.data(), 1, b.size(), f) != b.size()) Die("read"); fclose(f); return b; }
static uint32_t Get(const Bytes& b, size_t at) { if (at + 4 > b.size()) Die("a word beyond the end: %x", at); uint32_t v; memcpy(&v, &b[at], 4); return v; }
static void Put(Bytes& b, size_t at, uint32_t v) { if (at + 4 > b.size()) Die("a word beyond the end: %x", at); memcpy(&b[at], &v, 4); }

struct Header {
  uint32_t uid1, uid2, uid3, uid_checksum, signature, header_crc, module_version, compression;
  uint32_t tools_version, time_lo, time_hi, flags, code_size, data_size, heap_min, heap_max;
  uint32_t stack_size, bss_size, entry, code_base, data_base, dll_refs, export_offset, export_count;
  uint32_t text_size, code_offset, data_offset, import_offset, code_reloc_offset, data_reloc_offset; uint16_t priority, cpu;
  uint32_t uncompressed_size, sid, vid, caps[2], exception_descriptor, spare2; uint16_t export_desc_size; uint8_t export_desc_type, export_desc;
};
static_assert(sizeof(Header) == 0x9c, "E32ImageHeaderV");
enum { kBytePair = 0x102822AA };

static uint32_t Crc32(const uint8_t* p, size_t n) {  // Mem::Crc32, which starts with 0
  uint32_t c = 0;
  while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0); }
  return c;
}
static uint32_t UidChecksum(const uint32_t* uids) {  // CCITT over even and odd bytes
  const uint8_t* p = (const uint8_t*)uids; uint16_t r[2] = {0, 0};
  for (int i = 0; i < 12; i++) { uint16_t& c = r[i & 1]; c ^= p[i] << 8; for (int k = 0; k < 8; k++) c = c & 0x8000 ? c << 1 ^ 0x1021 : c << 1; }
  return (uint32_t)r[1] << 16 | r[0];
}

// ---- byte pairs: a byte that a page does not use stands for two others ------------------------------

static Bytes PackPage(const uint8_t* in, size_t size) {
  std::vector<uint8_t> d(in, in + size);
  int count[256] = {0};
  for (uint8_t c : d) count[c]++;
  // The marker: before a byte that is meant itself. The rarest one takes the part.
  int marker = 0;
  for (int c = 0; c < 256; c++) if (count[c] < count[marker]) marker = c;
  struct Pair { uint8_t token, a, b; };
  std::vector<Pair> pairs;
  // Work on units: values < 256 stand for themselves, tokens too once they are free.
  std::vector<uint16_t> u(d.begin(), d.end());
  bool token_used[256] = {false}; token_used[marker] = true;
  static thread_local std::vector<uint16_t> seen; seen.assign(65536, 0);
  int literals = count[marker];
  for (int round = 0; round < 255; round++) {
    std::vector<int> touched;
    int best = -1, most = 0;
    for (size_t i = 0; i + 1 < u.size(); i++) {
      if (u[i] >= 256 || u[i + 1] >= 256) continue;  // an escaped byte is in no pair
      if (u[i] == marker || u[i + 1] == marker) continue;
      int k = u[i] << 8 | u[i + 1];
      if (!seen[k]++) touched.push_back(k);
      if (seen[k] > most) { most = seen[k]; best = k; }
      if (i + 2 < u.size() && u[i] == u[i + 1] && u[i + 1] == u[i + 2]) i++;
    }
    for (int k : touched) seen[k] = 0;
    if (best < 0) break;
    int token = -1;
    for (int c = 0; c < 256; c++) if (!token_used[c] && (token < 0 || count[c] < count[token])) token = c;
    if (token < 0) break;
    // A pair costs 3 bytes, every byte that is the token itself one more.
    if (most - 3 - count[token] <= 0) break;
    for (size_t i = 0; i < u.size(); i++) if (u[i] == token) u[i] = 256 + token;
    literals += count[token];
    int a = best >> 8, b = best & 255;
    if (a == token || b == token) { // the pair was made of the token's own byte: not any more
      for (size_t i = 0; i < u.size(); i++) if (u[i] == 256 + token) u[i] = token;
      literals -= count[token];
      token_used[token] = true;  // leave this byte alone
      continue;
    }
    size_t w = 0; int n = 0;
    for (size_t i = 0; i < u.size();) {
      if (i + 1 < u.size() && u[i] == a && u[i + 1] == b) { u[w++] = token; i += 2; n++; } else u[w++] = u[i++];
    }
    u.resize(w);
    count[a] -= n; count[b] -= n; count[token] = n;
    // (What a pair is made of has to go on standing for itself.)
    token_used[token] = token_used[a] = token_used[b] = true;
    pairs.push_back({(uint8_t)token, (uint8_t)a, (uint8_t)b});
  }
  Bytes out;
  std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.token < y.token; });
  out.push_back((uint8_t)pairs.size());
  if (!pairs.empty()) {
    out.push_back((uint8_t)marker);
    if (pairs.size() < 32) for (auto& p : pairs) { out.push_back(p.token); out.push_back(p.a); out.push_back(p.b); }
    else {
      size_t at = out.size(); out.resize(at + 32);
      for (auto& p : pairs) out[at + p.token / 8] |= 1 << (p.token % 8);
      for (auto& p : pairs) { out.push_back(p.a); out.push_back(p.b); }
    }
    for (uint16_t v : u) { if (v >= 256 || v == marker) out.push_back((uint8_t)marker); out.push_back((uint8_t)v); }
  }
  if (pairs.empty() || out.size() > size) { out.assign(1, 0); out.insert(out.end(), in, in + size); }
  return out;
}

static size_t UnpackPage(const uint8_t* s, size_t n, uint8_t* to, size_t room) {
  const uint8_t* e = s + n; size_t w = 0;
  int left[256], right[256];
  for (int i = 0; i < 256; i++) left[i] = -1;
  int pairs = *s++, marker = -1;
  if (pairs) {
    marker = *s++;
    if (pairs < 32) while (pairs--) { left[s[0]] = s[1]; right[s[0]] = s[2]; s += 3; }
    else { const uint8_t* mask = s; s += 32; for (int b = 0; b < 256; b++) if (mask[b / 8] >> (b % 8) & 1) { left[b] = s[0]; right[b] = s[1]; s += 2; } }
  }
  uint8_t stack[512]; int depth = 0;
  while (s < e || depth) {
    int b;
    if (depth) b = stack[--depth];
    else { b = *s++; if (b == marker) { if (w == room || s == e) return 0; to[w++] = *s++; continue; } }
    if (left[b] >= 0) { if (depth > 500) return 0; stack[depth++] = right[b]; stack[depth++] = left[b]; continue; }
    if (w == room) return 0;
    to[w++] = b;
  }
  return w;
}

static Bytes PackPages(const uint8_t* p, size_t size) {
  size_t pages = (size + 4095) / 4096;
  if (pages > 65535) Die("too many pages: %u", pages);
  std::vector<Bytes> packed(pages);
  std::atomic<size_t> next{0};
  std::vector<std::thread> threads;
  unsigned n = std::max(1u, std::min(10u, std::thread::hardware_concurrency()));
  for (unsigned t = 0; t < n; t++) threads.emplace_back([&] { for (size_t i; (i = next++) < pages;) packed[i] = PackPage(p + i * 4096, std::min<size_t>(4096, size - i * 4096)); });
  for (auto& t : threads) t.join();
  size_t sum = 10 + 2 * pages;
  for (auto& b : packed) sum += b.size();
  Bytes out(10 + 2 * pages);
  Put(out, 0, sum); Put(out, 4, size); out[8] = pages; out[9] = pages >> 8;
  for (size_t i = 0; i < pages; i++) { out[10 + 2 * i] = packed[i].size(); out[11 + 2 * i] = packed[i].size() >> 8; }
  for (auto& b : packed) out.insert(out.end(), b.begin(), b.end());
  return out;
}

static Bytes UnpackPages(const Bytes& f, size_t& at) {
  uint32_t sum = Get(f, at), size = Get(f, at + 4); unsigned pages = f[at + 8] | f[at + 9] << 8;
  Bytes out(size);
  size_t from = at + 10 + 2 * pages, to = 0;
  for (unsigned i = 0; i < pages; i++) {
    unsigned n = f[at + 10 + 2 * i] | f[at + 11 + 2 * i] << 8;
    if (from + n > f.size()) Die("page %u is cut off", i);
    size_t got = UnpackPage(&f[from], n, &out[to], size - to);
    if (got != std::min<size_t>(4096, size - to)) Die("page %u does not unpack (%u bytes)", i, got);
    from += n; to += got;
  }
  if (to != size) Die("%u bytes instead of %u", to, size);
  if (from != at + sum) printf("(the stream says it has %u bytes, its pages %zu)\n", sum, from - at);
  at += sum;
  return out;
}

// ---- the engine's ELF file ---------------------------------------------------------------------------------

struct Image {
  uint32_t code_base, data_base, bss, entry, tls_at, tls_file, tls_size, tls_align;
  Bytes code, data;
  std::vector<uint32_t> relocs;  // addresses, sorted
};
static Image Load(const char* path) {
  Bytes f = ReadFile(path); Image m = {};
  Elf32_Ehdr* eh = (Elf32_Ehdr*)f.data(); Elf32_Phdr* ph = (Elf32_Phdr*)&f[eh->e_phoff]; Elf32_Shdr* sh = (Elf32_Shdr*)&f[eh->e_shoff];
  if (memcmp(eh->e_ident, ELFMAG, 4) || eh->e_machine != EM_ARM) Die("no ELF file for ARM");
  m.entry = eh->e_entry; m.tls_align = 4;
  for (int i = 0; i < eh->e_phnum; i++) {
    if (ph[i].p_type == PT_TLS) { m.tls_at = ph[i].p_vaddr; m.tls_file = ph[i].p_filesz; m.tls_size = ph[i].p_memsz; m.tls_align = std::max(4u, ph[i].p_align); }
    if (ph[i].p_type != PT_LOAD) continue;
    if (ph[i].p_vaddr % 4096) Die("a part that begins within a page: %x", ph[i].p_vaddr);
    Bytes part(f.begin() + ph[i].p_offset, f.begin() + ph[i].p_offset + ph[i].p_filesz);
    if (ph[i].p_flags & PF_W) { if (m.data_base) Die("two parts of data"); m.data_base = ph[i].p_vaddr; m.data = part; m.data.resize((part.size() + 3) & ~3u); m.bss = ph[i].p_memsz > m.data.size() ? (ph[i].p_memsz - m.data.size() + 3) & ~3u : 0; }
    else { if (m.code_base) Die("two parts of code"); m.code_base = ph[i].p_vaddr; m.code = part; m.code.resize((part.size() + 3) & ~3u); }
  }
  for (int i = 0; i < eh->e_shnum; i++) {
    if (sh[i].sh_type != SHT_REL || !(sh[i].sh_flags & SHF_ALLOC)) continue;
    Elf32_Rel* r = (Elf32_Rel*)&f[sh[i].sh_offset];
    for (unsigned k = 0; k < sh[i].sh_size / 8; k++) {
      if (ELF32_R_TYPE(r[k].r_info) != R_ARM_RELATIVE) Die("relocation of type %u at %x", ELF32_R_TYPE(r[k].r_info), r[k].r_offset);
      m.relocs.push_back(r[k].r_offset);
    }
  }
  // 0 is no address: a weak reference to what is not there stays what it is.
  m.relocs.erase(std::remove_if(m.relocs.begin(), m.relocs.end(), [&](uint32_t r) { return !Get(r >= m.data_base ? m.data : m.code, r - (r >= m.data_base ? m.data_base : m.code_base)); }), m.relocs.end());
  std::sort(m.relocs.begin(), m.relocs.end());
  return m;
}

// What the program that loads the DLL finds at its first export (host/symbian/engine.h).
struct Info { uint32_t magic, entry, tls_image, tls_file_size, tls_size, tls_align, from_start; };

static void Append(Bytes& b, const void* p, size_t n) { b.insert(b.end(), (const uint8_t*)p, (const uint8_t*)p + n); }

static Bytes Relocs(const Image& m, bool of_code, uint32_t base, const Bytes& part, std::vector<uint32_t> places) {
  Bytes out(8); uint32_t count = 0;
  std::sort(places.begin(), places.end());
  for (size_t i = 0; i < places.size();) {
    uint32_t page = (places[i] - base) & ~4095u; size_t head = out.size(); out.resize(head + 8); Put(out, head, page);
    for (; i < places.size() && ((places[i] - base) & ~4095u) == page; i++) {
      uint32_t at = places[i] - base, v = Get(part, at); uint16_t e = at & 4095;
      if (at & 3) Die("an address at an odd place: %x", places[i]);
      if (v >= m.data_base && v <= m.data_base + m.data.size() + m.bss) e |= 0x2000;
      else if (v >= m.code_base && v <= m.code_base + m.code.size() + 4096) e |= 0x1000;
      else Die("%x holds %x, which is in no part", places[i], v);
      Append(out, &e, 2); count++;
    }
    if (out.size() % 4) { uint16_t none = 0; Append(out, &none, 2); }
    Put(out, head + 4, out.size() - head);
  }
  Put(out, 0, out.size() - 8); Put(out, 4, count);
  if (!count) out.clear();
  return out;
}

static int Make(int argc, char** argv) {
  if (argc < 5) Die("make IMAGE.elf OUT.dll UID3 [none|bytepair]");
  Image m = Load(argv[2]);
  bool pack = argc < 6 || strcmp(argv[5], "none");
  // Behind the code: a function that does nothing (the loader calls a DLL's
  // entry), the information, and the table of exports, whose places are of ours.
  std::vector<uint32_t> code_places, data_places;
  for (uint32_t r : m.relocs) (r >= m.data_base ? data_places : code_places).push_back(r);
  uint32_t nothing = m.code_base + m.code.size();
  const uint32_t code[2] = {0xE3A00000, 0xE12FFF1E};  // mov r0, #0; bx lr
  Append(m.code, code, 8);
  uint32_t info_at = m.code_base + m.code.size();
  Info info = {0x56534531, m.entry, m.tls_file ? m.tls_at : m.code_base + (m.tls_at & (m.tls_align - 1)), m.tls_file, m.tls_size, m.tls_align, info_at - m.code_base};
  Append(m.code, &info, sizeof info);
  code_places.push_back(info_at + 4); code_places.push_back(info_at + 8);
  uint32_t exports_at = m.code_base + m.code.size();
  Append(m.code, &info_at, 4);
  code_places.push_back(exports_at);

  Header h; memset(&h, 0, sizeof h);
  h.uid1 = 0x10000079; h.uid2 = 0x1000008d; h.uid3 = strtoul(argv[4], NULL, 0); h.uid_checksum = UidChecksum(&h.uid1);
  h.signature = 0x434F5045; h.module_version = 0x000A0000; h.compression = pack ? kBytePair : 0;
  h.tools_version = 2 | 2 << 8 | 0 << 16; h.time_lo = 0; h.time_hi = 0x00e30000;
  // A DLL, EABI, EKA2's entry, its code read page by page, VFPv2, header V, imports as ELF has them.
  h.flags = 0x1 | 0x8 | 0x20 | 0x200 | 0x400 | 0x00100000 | 0x02000000 | 0x10000000;
  h.code_size = m.code.size(); h.text_size = m.code.size(); h.data_size = m.data.size(); h.bss_size = m.bss; h.entry = nothing - m.code_base;
  h.heap_min = 0x1000; h.heap_max = 0x100000; h.stack_size = 0x2000;
  h.code_base = m.code_base; h.data_base = m.data_base; h.priority = 350; h.cpu = 0x2001;
  h.sid = h.uid3;
  // Not less than the program that loads it has: what a user may grant
  // (NetworkServices LocalServices ReadUserData WriteUserData Location UserEnvironment).
  h.caps[0] = 0xBE000;
  Bytes body = m.code;
  size_t start = sizeof h;  // (its last byte is the first of the description of exports, which has no holes)
  h.code_offset = start; h.export_offset = start + exports_at - m.code_base; h.export_count = 1;
  if (!m.data.empty()) { h.data_offset = start + body.size(); body.insert(body.end(), m.data.begin(), m.data.end()); }
  Bytes r = Relocs(m, true, m.code_base, m.code, code_places);
  if (!r.empty()) { h.code_reloc_offset = start + body.size(); body.insert(body.end(), r.begin(), r.end()); }
  Bytes d = Relocs(m, false, m.data_base, m.data, data_places);
  if (!d.empty()) { h.data_reloc_offset = start + body.size(); body.insert(body.end(), d.begin(), d.end()); }
  h.uncompressed_size = pack ? body.size() : 0;
  h.header_crc = 0xc90fdaa2; h.header_crc = Crc32((uint8_t*)&h, sizeof h);
  Bytes out; Append(out, &h, sizeof h);
  if (pack) {
    Bytes a = PackPages(body.data(), m.code.size()), b = PackPages(body.data() + m.code.size(), body.size() - m.code.size());
    out.insert(out.end(), a.begin(), a.end()); out.insert(out.end(), b.begin(), b.end());
  } else out.insert(out.end(), body.begin(), body.end());
  FILE* f = fopen(argv[3], "wb"); if (!f || fwrite(out.data(), 1, out.size(), f) != out.size() || fclose(f)) Die("cannot write");
  printf("code %.1f MB, data %.2f MB, bss %.2f MB, %zu addresses in the code, %zu in the data -> %.1f MB\n", m.code.size() / 1e6, m.data.size() / 1e6, m.bss / 1e6, code_places.size(), data_places.size(), out.size() / 1e6);
  return 0;
}

struct Loaded { Header h; Bytes body; };
static Loaded LoadE32(const char* path, bool say) {
  Bytes f = ReadFile(path); Loaded l; memcpy(&l.h, f.data(), sizeof l.h);
  Header h = l.h; uint32_t crc = h.header_crc; Bytes head(f.begin(), f.begin() + h.code_offset); Put(head, 0x14, 0xc90fdaa2); uint32_t want = Crc32(head.data(), head.size());
  if (say) {
    printf("uids %x %x %x (sum %x, should be %x) crc %x (should be %x)\ncompression %x flags %x tools %x\n", h.uid1, h.uid2, h.uid3, h.uid_checksum, UidChecksum(&h.uid1), crc, want, h.compression, h.flags, h.tools_version);
    printf("code %x data %x bss %x text %x entry %x bases %x %x stack %x heap %x %x\n", h.code_size, h.data_size, h.bss_size, h.text_size, h.entry, h.code_base, h.data_base, h.stack_size, h.heap_min, h.heap_max);
    printf("offsets: code %x data %x imports %x (%u dlls) exports %x (%u) relocs %x %x; priority %u cpu %x; size %x; sid %x vid %x caps %x %x exidx %x exportdesc %x %x %x\n", h.code_offset, h.data_offset, h.import_offset, h.dll_refs, h.export_offset, h.export_count, h.code_reloc_offset, h.data_reloc_offset, h.priority, h.cpu, h.uncompressed_size, h.sid, h.vid, h.caps[0], h.caps[1], h.exception_descriptor, h.export_desc_size, h.export_desc_type, h.export_desc);
  } else if (crc != want || h.uid_checksum != UidChecksum(&h.uid1)) Die("the header's sums are wrong");
  size_t at = h.code_offset;
  if (h.compression == kBytePair) {
    l.body = UnpackPages(f, at); size_t code = l.body.size(); Bytes rest = UnpackPages(f, at); l.body.insert(l.body.end(), rest.begin(), rest.end());
    if (say) printf("unpacks: code %zx, the rest %zx, file %zx of %zx\n", code, rest.size(), at, f.size());
  } else if (!h.compression) l.body.assign(f.begin() + at, f.end());
  else Die("compression %x is not known here", h.compression);
  return l;
}

static void Move(Bytes& body, const Header& h, uint32_t reloc_offset, uint32_t part_offset, uint32_t code_delta, uint32_t data_delta) {
  if (!reloc_offset) return;
  size_t at = reloc_offset - h.code_offset, end = at + 8 + Get(body, at); at += 8;
  while (at < end) {
    uint32_t page = Get(body, at), size = Get(body, at + 4);
    for (size_t k = at + 8; k < at + size; k += 2) {
      unsigned e = body[k] | body[k + 1] << 8; if (!e) continue;
      size_t w = part_offset - h.code_offset + page + (e & 4095);
      Put(body, w, Get(body, w) + ((e >> 12) == 1 ? code_delta : data_delta));
    }
    at += size;
  }
}

static int Check(char** argv) {
  Image m = Load(argv[2]); Loaded l = LoadE32(argv[3], false);
  const uint32_t cd = 0x61234000, dd = 0x01780000;
  Move(l.body, l.h, l.h.code_reloc_offset, l.h.code_offset, cd, dd); Move(l.body, l.h, l.h.data_reloc_offset, l.h.data_offset, cd, dd);
  for (uint32_t r : m.relocs) {
    Bytes& p = r >= m.data_base ? m.data : m.code; uint32_t at = r - (r >= m.data_base ? m.data_base : m.code_base), v = Get(p, at);
    Put(p, at, v + (v >= m.data_base ? dd : cd));
  }
  if (memcmp(l.body.data(), m.code.data(), m.code.size())) Die("the code differs");
  if (memcmp(l.body.data() + l.h.data_offset - l.h.code_offset, m.data.data(), m.data.size())) Die("the data differs");
  uint32_t info = Get(l.body, l.h.export_offset - l.h.code_offset) - l.h.code_base - cd;
  if (Get(l.body, info) != 0x56534531 || Get(l.body, info + 4) != m.entry + cd) Die("the information is wrong");
  printf("the same: %zu bytes of code, %zu of data, %zu addresses moved\n", m.code.size(), m.data.size(), m.relocs.size());
  return 0;
}

int main(int argc, char** argv) {
  if (argc >= 3 && !strcmp(argv[1], "make")) return Make(argc, argv);
  if (argc >= 3 && !strcmp(argv[1], "show")) { LoadE32(argv[2], true); return 0; }
  if (argc >= 4 && !strcmp(argv[1], "check")) return Check(argv);
  Die("make, show or check");
}
