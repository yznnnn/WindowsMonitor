#include "app/app.h"
#include "platform/win32_utils.h"
#include "core/temperature_payload.h"
#include "wm_version.h"

#include <windows.h>
#include <shellapi.h>

#include <string>

namespace {

bool GetSingleCommandLineArgument(std::wstring& argument) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == nullptr) {
        return false;
    }
    bool found = argc == 2;
    if (found) {
        argument = argv[1];
    }
    LocalFree(argv);
    return found;
}

void WriteStandardOutput(const std::wstring& text) {
    HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    bool ownHandle = false;
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
            return;
        }
        handle = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return;
        }
        ownHandle = true;
    }

    DWORD consoleMode = 0;
    if (GetConsoleMode(handle, &consoleMode) != FALSE) {
        DWORD written = 0;
        WriteConsoleW(handle, text.c_str(), static_cast<DWORD>(text.size()), &written, nullptr);
    } else {
        const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(),
                                             static_cast<int>(text.size()), nullptr, 0, nullptr,
                                             nullptr);
        if (size > 0) {
            std::string bytes(static_cast<std::size_t>(size), '\0');
            WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                bytes.data(), size, nullptr, nullptr);
            DWORD written = 0;
            WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
        }
    }
    if (ownHandle) {
        CloseHandle(handle);
    }
}

}  // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    std::wstring argument;
    if (GetSingleCommandLineArgument(argument)) {
        if (argument == L"--version") {
            WriteStandardOutput(L"WindowsMonitor " + std::wstring(wm::kVersion) + L"\n");
            return 0;
        }
        if (argument == L"--prepare-temperature") {
            std::wstring error;
            const std::wstring helper = wm::EnsureTemperaturePayload(&error);
            if (helper.empty()) {
                WriteStandardOutput((error.empty() ? L"无法准备温度辅助进程" : error) + L"\n");
                return 1;
            }
            WriteStandardOutput(helper + L"\n");
            return 0;
        }
    }

    wm::EnablePerMonitorDpiAwareness();
    wm::App app(instance);
    return app.Run();
}
