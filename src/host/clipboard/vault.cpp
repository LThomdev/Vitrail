#include "vault.h"

#include <bcrypt.h>
#include <dpapi.h>

#include <cstring>

namespace vitrail::clipboard {
namespace {

constexpr size_t kNonce = 12, kTag = 16;

// A virus scanner or a backup can have a file open for a moment.
template <typename Fn>
bool Patiently(Fn attempt) {
  for (int tries = 0;; ++tries) {
    if (attempt()) return true;
    const DWORD error = GetLastError();
    const bool busy = error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED;
    if (!busy || tries >= 5) return false;
    Sleep(30);
  }
}

bool ReadWhole(const std::wstring& path, Bytes& out) {
  HANDLE file = INVALID_HANDLE_VALUE;
  Patiently([&] {
    file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
    return file != INVALID_HANDLE_VALUE;
  });
  if (file == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size{};
  DWORD read = 0;
  bool ok = GetFileSizeEx(file, &size) && size.QuadPart < 512ll * 1024 * 1024;
  if (ok) {
    out.resize(static_cast<size_t>(size.QuadPart));
    ok = ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) && read == out.size();
  }
  CloseHandle(file);
  return ok;
}

bool WriteWhole(const std::wstring& path, const Bytes& data) {
  const std::wstring temp = path + L".tmp";
  HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const bool ok =
      WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) && written == data.size();
  CloseHandle(file);
  if (ok && Patiently([&] { return MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE; })) {
    return true;
  }
  const DWORD error = GetLastError();
  DeleteFileW(temp.c_str());
  SetLastError(error);
  return false;
}

// Encrypts or decrypts everything after the nonce and tag, in place.
bool Crypt(const std::array<BYTE, 32>& key, Bytes& file, bool encrypt) {
  BCRYPT_KEY_HANDLE handle = nullptr;
  if (BCryptGenerateSymmetricKey(BCRYPT_AES_GCM_ALG_HANDLE, &handle, nullptr, 0, const_cast<BYTE*>(key.data()),
                                 static_cast<ULONG>(key.size()), 0) != 0) {
    return false;
  }
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
  BCRYPT_INIT_AUTH_MODE_INFO(info);
  info.pbNonce = file.data();
  info.cbNonce = kNonce;
  info.pbTag = file.data() + kNonce;
  info.cbTag = kTag;
  BYTE* body = file.data() + kNonce + kTag;
  const ULONG size = static_cast<ULONG>(file.size() - kNonce - kTag);
  ULONG done = 0;
  const NTSTATUS status = encrypt ? BCryptEncrypt(handle, body, size, &info, nullptr, 0, body, size, &done, 0)
                                  : BCryptDecrypt(handle, body, size, &info, nullptr, 0, body, size, &done, 0);
  BCryptDestroyKey(handle);
  return status == 0 && done == size;
}

}  // namespace

Vault::~Vault() { SecureZeroMemory(key_.data(), key_.size()); }

bool Vault::Open(const std::wstring& keyFile) {
  Bytes stored;
  if (GetFileAttributesW(keyFile.c_str()) != INVALID_FILE_ATTRIBUTES) {
    if (!ReadWhole(keyFile, stored)) return false;
    DATA_BLOB in{static_cast<DWORD>(stored.size()), stored.data()}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    const bool ok = out.cbData == key_.size();
    if (ok) memcpy(key_.data(), out.pbData, key_.size());
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return ok;
  }
  if (BCryptGenRandom(nullptr, key_.data(), static_cast<ULONG>(key_.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    return false;
  }
  DATA_BLOB in{static_cast<DWORD>(key_.size()), key_.data()}, out{};
  if (!CryptProtectData(&in, L"Vitrail clipboard history", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                        &out)) {
    return false;
  }
  stored.assign(out.pbData, out.pbData + out.cbData);
  LocalFree(out.pbData);
  return WriteWhole(keyFile, stored);
}

bool Vault::Write(const std::wstring& path, const void* data, size_t size) const {
  Bytes file(kNonce + kTag + size);
  if (BCryptGenRandom(nullptr, file.data(), kNonce, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return false;
  if (size) memcpy(file.data() + kNonce + kTag, data, size);
  return Crypt(key_, file, true) && WriteWhole(path, file);
}

bool Vault::Read(const std::wstring& path, Bytes& out) const {
  if (!ReadWhole(path, out) || out.size() < kNonce + kTag || !Crypt(key_, out, false)) {
    out.clear();
    return false;
  }
  out.erase(out.begin(), out.begin() + kNonce + kTag);
  return true;
}

Hash HashOf(const void* data, size_t size) {
  BYTE full[32] = {};
  BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, static_cast<PUCHAR>(const_cast<void*>(data)),
             static_cast<ULONG>(size), full, sizeof(full));
  Hash hash;
  memcpy(hash.data(), full, hash.size());
  return hash;
}

}  // namespace vitrail::clipboard
