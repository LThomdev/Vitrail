#pragma once

#include "common.h"

namespace vitrail {

// %LOCALAPPDATA%\Vitrail, created on first use. All of Vitrail's data stays here.
const std::wstring& DataDir();

// Full path of a file inside DataDir().
std::wstring DataFile(std::wstring_view name);

}  // namespace vitrail
