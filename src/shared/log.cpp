#include "log.h"

#include <cstdarg>
#include <cstdio>

#include "common.h"
#include "paths.h"

namespace vitrail {
namespace {

constexpr LONGLONG kMaxLogBytes = 1024 * 1024;
SRWLOCK g_lock = SRWLOCK_INIT;
const wchar_t* g_fileName = L"vitrail.log";

void RotateIfLarge(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA info{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return;
  const LONGLONG size = (static_cast<LONGLONG>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
  if (size < kMaxLogBytes) return;
  const std::wstring old = path + L".old";
  MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
}

}  // namespace

void SetLogFileName(const wchar_t* name) { g_fileName = name; }

void Log(const wchar_t* format, ...) {
  wchar_t message[1024];
  va_list args;
  va_start(args, format);
  _vsnwprintf_s(message, _TRUNCATE, format, args);
  va_end(args);

  SYSTEMTIME t;
  GetLocalTime(&t);
  wchar_t line[1200];
  const int len = swprintf_s(line, L"%04u-%02u-%02u %02u:%02u:%02u.%03u [%lu] %s\r\n", t.wYear, t.wMonth,
                             t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, GetCurrentThreadId(),
                             message);
  if (len <= 0) return;
  OutputDebugStringW(line);

  char utf8[3600];
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, line, len, utf8, sizeof(utf8), nullptr, nullptr);
  if (bytes <= 0) return;

  AcquireSRWLockExclusive(&g_lock);
  static const std::wstring path = DataFile(g_fileName);
  RotateIfLarge(path);
  HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    WriteFile(file, utf8, static_cast<DWORD>(bytes), &written, nullptr);
    CloseHandle(file);
  }
  ReleaseSRWLockExclusive(&g_lock);
}

}  // namespace vitrail
