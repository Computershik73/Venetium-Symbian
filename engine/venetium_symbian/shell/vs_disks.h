// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The phone's disks: how much is free on them, where Venetium puts files on each,
// and how the phone's file manager names these. The cache's disk is the user's
// choice: C: is the phone's own memory, and small.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_DISKS_H_
#define VENETIUM_SYMBIAN_SHELL_VS_DISKS_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "venetium_symbian/shell/vs_app.h"

namespace venetium {

inline constexpr int64_t kMB = 1024 * 1024;
// What is to be left of a disk whatever is written to it.
inline constexpr int64_t kSpare = 2 * kMB;

// Those one can write to, C: first.
std::vector<VsDrive> Drives();
std::optional<VsDrive> DriveOf(char letter);
// For large files: the one chosen with |setting| ("download-disk"), else the emptiest.
std::optional<VsDrive> DriveFor(const char* setting);

std::u16string DiskName(char letter);  // "E:"
// As the phone counts: a megabyte has 1024 KB. |up|: what is needed is never told as
// less than it is, what is free never as more.
std::u16string SizeText(int64_t bytes, bool up);
// "E:\Downloads\a.sis" for "/e/Downloads/a.sis".
std::u16string ShownPath(const base::FilePath& path);
// Without what no file's name may have there.
std::string NameForDisk(const std::string& name);

// The phone's own program for such files opens it (its installer, a package). -> 0,
// or an error.
long OpenWithPhone(const base::FilePath& path);

// Where the engine's caches are: |profile|, or the disk chosen in the settings, if it
// is there. The first call decides for as long as the browser runs, and has what
// is left of the caches at any other place deleted.
base::FilePath CacheFolder(const base::FilePath& profile);

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_DISKS_H_
