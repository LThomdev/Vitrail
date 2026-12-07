#include "embedded.h"

#include <cstring>
#include <vector>

#include "../shared/log.h"
#include "../shared/paths.h"

namespace vitrail {
namespace {

// The file holds exactly these bytes. A copy cut short (a full disk, a crash) must not be loaded.
bool FileIs(const std::wstring& path, const BYTE* data, DWORD size) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                            nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER length{};
  bool same = GetFileSizeEx(file, &length) && length.QuadPart == size;
  std::vector<BYTE> buffer(64 * 1024);
  for (DWORD at = 0; same && at < size;) {
    DWORD read = 0;
    same = ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read > 0 &&
           read <= size - at && memcmp(buffer.data(), data + at, read) == 0;
    at += read;
  }
  CloseHandle(file);
  return same;
}

bool WriteWhole(const std::wstring& path, const BYTE* data, DWORD size) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const bool ok = WriteFile(file, data, size, &written, nullptr) && written == size;
  const DWORD error = GetLastError();
  CloseHandle(file);
  if (!ok) SetLastError(error);
  return ok;
}

void DeleteOthers(const std::wstring& dir, const wchar_t* base, const std::wstring& keep) {
  WIN32_FIND_DATAW fd;
  HANDLE find = FindFirstFileW((dir + L"\\" + base + L"-*.dll").c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) return;
  do {
    if (keep != fd.cFileName) DeleteFileW((dir + L"\\" + fd.cFileName).c_str());  // fails harmlessly while loaded
  } while (FindNextFileW(find, &fd));
  FindClose(find);
}

}  // namespace

std::wstring ExtractDll(EmbeddedDll dll) {
  const wchar_t* base = dll == EmbeddedDll::Tap ? L"VitrailTap" : L"VitrailShell";
  HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(static_cast<int>(dll)), RT_RCDATA);
  HGLOBAL loaded = resource ? LoadResource(nullptr, resource) : nullptr;
  const auto* data = loaded ? static_cast<const BYTE*>(LockResource(loaded)) : nullptr;
  const DWORD size = resource ? SizeofResource(nullptr, resource) : 0;
  if (!data || !size) {
    Log(L"%s.dll is missing from Vitrail.exe (%lu).", base, GetLastError());
    return {};
  }
  unsigned long long hash = 14695981039346656037ull;  // FNV-1a
  for (DWORD i = 0; i < size; ++i) hash = (hash ^ data[i]) * 1099511628211ull;

  const std::wstring dir = DataFile(L"tap");
  CreateDirectoryW(dir.c_str(), nullptr);
  wchar_t name[64];
  swprintf_s(name, L"%s-%016llX.dll", base, hash);
  const std::wstring target = dir + L"\\" + name;
  DeleteOthers(dir, base, name);
  if (FileIs(target, data, size)) return target;

  // Under another name first, so the final name never holds half a file. Start and Quick Settings can
  // both be loading at once, each from its own thread.
  const std::wstring partial = target + L"." + std::to_wstring(GetCurrentThreadId());
  if (!WriteWhole(partial, data, size) || !MoveFileExW(partial.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    const DWORD error = GetLastError();
    DeleteFileW(partial.c_str());
    if (FileIs(target, data, size)) return target;  // the other thread was faster
    Log(L"Writing %s failed (%lu).", target.c_str(), error);
    return {};
  }
  return target;
}

}  // namespace vitrail
