#pragma once

#include <array>
#include <vector>

#include "../../shared/common.h"

namespace vitrail::clipboard {

using Bytes = std::vector<BYTE>;

// Encrypted files. Each file is AES-256-GCM with its own nonce. The key is random, made on first use and
// stored next to the files, itself encrypted by Windows for this user account (DPAPI), so a copy of the
// folder can't be read on another PC or by another user. Programs running as this user can read it, as
// with anything DPAPI protects. Safe to use from several threads once Open() has returned.
class Vault {
 public:
  ~Vault();
  // Loads the key from `keyFile`, or makes one if the file doesn't exist. False if the key can't be read.
  bool Open(const std::wstring& keyFile);
  bool Write(const std::wstring& path, const void* data, size_t size) const;  // replaces the file in one step
  bool Read(const std::wstring& path, Bytes& out) const;

 private:
  std::array<BYTE, 32> key_{};
};

// The first 16 bytes of the data's SHA-256.
using Hash = std::array<BYTE, 16>;
Hash HashOf(const void* data, size_t size);

}  // namespace vitrail::clipboard
