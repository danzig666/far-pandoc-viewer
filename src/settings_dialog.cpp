#include "settings_dialog.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include <windows.h>
#include <commdlg.h>
#include <plugin.hpp>

#include "globals.hpp"
#include "guid.hpp"
#include "messages.hpp"
#include "pandoc.hpp"
#include "settings.hpp"

namespace pandoc_viewer
{
namespace
{
enum DialogItemId
{
    DBox,
    DPathLabel,
    DPathEdit,
    DBrowse,
    DOutputBox,
    DPlain,
    DMarkdown,
    DTimeoutLabel,
    DTimeoutEdit,
    DLogging,
    DSeparator,
    DTest,
    DOk,
    DCancel,
    DCount
};

struct DialogState
{
    std::wstring pathText;
};

FarDialogItem MakeItem(
    const FARDIALOGITEMTYPES type,
    const intptr_t x1,
    const intptr_t y1,
    const intptr_t x2,
    const intptr_t y2,
    const FARDIALOGITEMFLAGS flags,
    const wchar_t* data,
    const intptr_t selected = 0)
{
    FarDialogItem item{};
    item.Type = type;
    item.X1 = x1;
    item.Y1 = y1;
    item.X2 = x2;
    item.Y2 = y2;
    item.Selected = selected;
    item.Flags = flags;
    item.Data = data;
    return item;
}

std::wstring DialogText(const HANDLE dialog, const intptr_t item)
{
    const auto* text = reinterpret_cast<const wchar_t*>(FarInfo().SendDlgMessage(
        dialog, DM_GETCONSTTEXTPTR, item, nullptr));
    return text ? std::wstring(text) : std::wstring{};
}

unsigned long long DialogTimeout(const HANDLE dialog)
{
    const auto value = DialogText(dialog, DTimeoutEdit);
    wchar_t* end = nullptr;
    errno = 0;
    const auto parsed = _wcstoui64(value.c_str(), &end, 10);
    if (errno || end == value.c_str())
        return 120;
    return ClampTimeoutSeconds(parsed);
}

void BrowseForPandoc(const HANDLE dialog, DialogState& state)
{
    std::vector<wchar_t> file(32768, L'\0');
    auto current = DialogText(dialog, DPathEdit);
    if (current.size() + 1 < file.size())
        std::copy(current.begin(), current.end(), file.begin());

    constexpr wchar_t filter[] = L"Pandoc executable (pandoc.exe)\0pandoc.exe\0Executables (*.exe)\0*.exe\0All files (*.*)\0*.*\0\0";
    OPENFILENAMEW open{};
    open.lStructSize = sizeof(open);
    open.hwndOwner = GetConsoleWindow();
    open.lpstrFilter = filter;
    open.lpstrFile = file.data();
    open.nMaxFile = static_cast<DWORD>(file.size());
    open.lpstrTitle = L"Select pandoc.exe";
    open.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (GetOpenFileNameW(&open))
    {
        state.pathText = file.data();
        FarInfo().SendDlgMessage(dialog, DM_SETTEXTPTR, DPathEdit, state.pathText.data());
    }
}

void TestPandoc(const HANDLE dialog)
{
    Settings temporary;
    temporary.configuredPandoc = DialogText(dialog, DPathEdit);
    temporary.timeoutSeconds = DialogTimeout(dialog);
    const auto info = RuntimePandoc().FindPandoc(temporary, true);
    if (!info.available)
    {
        ShowError(L"Pandoc was not found or could not be started.", info.error);
        return;
    }

    const auto readers = RuntimePandoc().GetReaders(info, temporary.timeoutSeconds, true);
    std::vector<std::wstring> lines{
        L"Pandoc found",
        L"",
        info.executable.wstring(),
        L"",
        info.version,
    };
    if (readers.available)
        lines.emplace_back(L"Input readers detected: " + std::to_wstring(readers.readers.size()));
    else
        lines.emplace_back(L"Input reader detection failed: " + readers.error);
    ShowMessage(GetMessage(MInformationTitle), lines, false);
}

intptr_t WINAPI DialogProc(const HANDLE dialog, const intptr_t message, const intptr_t param1, void* param2)
{
    try
    {
        DialogState* state = nullptr;
        if (message == DN_INITDIALOG)
            state = static_cast<DialogState*>(param2);
        else
            state = reinterpret_cast<DialogState*>(FarInfo().SendDlgMessage(dialog, DM_GETDLGDATA, 0, nullptr));

        if (message == DN_BTNCLICK && param1 == DBrowse && state)
        {
            BrowseForPandoc(dialog, *state);
            return TRUE;
        }
        if (message == DN_BTNCLICK && param1 == DTest)
        {
            TestPandoc(dialog);
            return TRUE;
        }
        return FarInfo().DefDlgProc(dialog, message, param1, param2);
    }
    catch (...)
    {
        return FALSE;
    }
}
}

bool ShowSettingsDialog()
{
    SettingsRepository repository;
    auto settings = repository.Load();
    DialogState state{settings.configuredPandoc.wstring()};
    auto timeoutText = std::to_wstring(settings.timeoutSeconds);

    std::array<FarDialogItem, DCount> items{
        MakeItem(DI_DOUBLEBOX, 3, 1, 76, 17, DIF_NONE, GetMessage(MConfigTitle)),
        MakeItem(DI_TEXT, 5, 2, 0, 0, DIF_NONE, GetMessage(MPandocPath)),
        MakeItem(DI_EDIT, 5, 3, 62, 3, DIF_FOCUS | DIF_EDITPATH | DIF_HISTORY, state.pathText.c_str()),
        MakeItem(DI_BUTTON, 64, 3, 74, 3, DIF_BTNNOCLOSE, GetMessage(MBrowse)),
        MakeItem(DI_SINGLEBOX, 5, 5, 74, 9, DIF_NONE, GetMessage(MOutputFormat)),
        MakeItem(DI_RADIOBUTTON, 7, 6, 28, 6, DIF_GROUP, GetMessage(MPlainText), settings.outputFormat == OutputFormat::Plain),
        MakeItem(DI_RADIOBUTTON, 7, 7, 32, 7, DIF_NONE, GetMessage(MMarkdown), settings.outputFormat == OutputFormat::Markdown),
        MakeItem(DI_TEXT, 7, 10, 0, 0, DIF_NONE, GetMessage(MTimeout)),
        MakeItem(DI_FIXEDIT, 28, 10, 35, 10, DIF_MASKEDIT, timeoutText.c_str()),
        MakeItem(DI_CHECKBOX, 7, 12, 45, 12, DIF_NONE, GetMessage(MLogging), settings.diagnosticLogging),
        MakeItem(DI_TEXT, 5, 14, 74, 14, DIF_SEPARATOR, L""),
        MakeItem(DI_BUTTON, 22, 15, 31, 15, DIF_BTNNOCLOSE | DIF_CENTERGROUP, GetMessage(MTest)),
        MakeItem(DI_BUTTON, 33, 15, 42, 15, DIF_DEFAULTBUTTON | DIF_CENTERGROUP, GetMessage(MOk)),
        MakeItem(DI_BUTTON, 44, 15, 55, 15, DIF_CENTERGROUP, GetMessage(MCancel)),
    };
    items[DPathEdit].History = L"PandocViewer.PandocPath";
    items[DTimeoutEdit].Mask = L"9999";

    const auto dialog = FarInfo().DialogInit(
        &kPluginGuid, &kConfigDialogGuid, -1, -1, 80, 19, L"Config",
        items.data(), items.size(), 0, FDLG_NONE, DialogProc, &state);
    if (dialog == INVALID_HANDLE_VALUE || !dialog)
        return false;

    const auto result = FarInfo().DialogRun(dialog);
    bool saved = false;
    if (result == DOk)
    {
        settings.configuredPandoc = DialogText(dialog, DPathEdit);
        settings.outputFormat = FarInfo().SendDlgMessage(dialog, DM_GETCHECK, DMarkdown, nullptr)
            ? OutputFormat::Markdown : OutputFormat::Plain;
        settings.timeoutSeconds = DialogTimeout(dialog);
        settings.diagnosticLogging = FarInfo().SendDlgMessage(dialog, DM_GETCHECK, DLogging, nullptr) != 0;
        saved = repository.Save(settings);
        RuntimePandoc().Invalidate();
    }
    FarInfo().DialogFree(dialog);
    return saved;
}
}
