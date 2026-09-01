#pragma once

#include <string>

#include <windows.h>

namespace pandoc_viewer
{
std::wstring FormatWin32Error(DWORD error);
}
