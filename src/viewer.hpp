#pragma once

#include <filesystem>
#include <string>

namespace pandoc_viewer
{
enum class InvocationKind
{
    PanelMenu,
    ExplicitCommand,
};

struct ViewResult
{
    bool success = false;
    std::wstring message;
};

std::filesystem::path CurrentPanelDirectory();
std::filesystem::path CurrentPanelFile();
ViewResult ViewDocument(const std::filesystem::path& source, InvocationKind invocation);
}
