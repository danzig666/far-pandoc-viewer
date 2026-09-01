#pragma once

#include <stdexcept>
#include <string>
#include <string_view>

inline void TestAssert(const bool condition, const std::string_view message)
{
    if (!condition)
        throw std::runtime_error(std::string(message));
}

inline void TestEqual(const std::wstring_view actual, const std::wstring_view expected, const std::string_view message)
{
    if (actual != expected)
        throw std::runtime_error(std::string(message));
}
