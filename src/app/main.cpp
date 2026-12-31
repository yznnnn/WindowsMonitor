#include "app/app.h"
#include "platform/win32_utils.h"
#include "core/secure_storage.h"
#include "core/temperature_payload.h"
#include "vnt/vnt_payload.h"
#include "wm_version.h"

#include <windows.h>
#include <dbghelp.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstring>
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

void PruneCrashDumps(const std::wstring& directory) {
    constexpr std::size_t kMaxKeptDumps = 3;
    struct DumpEntry {
        unsigned long long timestamp = 0;
        wchar_t name[MAX_PATH]{};
    };
    DumpEntry entries[128]{};
    std::size_t count = 0;

    const std::wstring pattern = directory + L"\\*.dmp";
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 && count < 128) {
                DumpEntry& entry = entries[count++];
                entry.timestamp =
                    (static_cast<unsigned long long>(data.ftCreationTime.dwHighDateTime) << 32) |
                    data.ftCreationTime.dwLowDateTime;
                lstrcpynW(entry.name, data.cFileName, MAX_PATH);
            }
        } while (FindNextFileW(find, &data) != FALSE);
        FindClose(find);
    }

    std::sort(entries, entries + count,
              [](const DumpEntry& a, const DumpEntry& b) {
                  return a.timestamp > b.timestamp;
              });
    for (std::size_t i = kMaxKeptDumps; i < count; ++i) {
        const std::wstring path = directory + L"\\" + entries[i].name;
        DeleteFileW(path.c_str());
    }
}

LONG CALLBACK CrashExceptionFilter(EXCEPTION_POINTERS* exceptionInfo) {
    try {
        wchar_t localAppData[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT,
                                      localAppData))) {
            const std::wstring directory =
                std::wstring(localAppData) + L"\\WindowsMonitor\\crash";
            SHCreateDirectoryExW(nullptr, directory.c_str(), nullptr);

            SYSTEMTIME now{};
            GetLocalTime(&now);
            wchar_t fileName[128]{};
            wsprintfW(fileName, L"\\WindowsMonitor-%04u%02u%02u-%02u%02u%02u-%lu.dmp",
                      now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
                      static_cast<unsigned long>(GetCurrentProcessId()));
            const std::wstring dumpPath = directory + fileName;

            HANDLE file = CreateFileW(dumpPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                      CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                // Load dbghelp on demand (from System32 only) so normal steady
                // state neither imports nor maps it into the working set.
                HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", nullptr,
                                                 LOAD_LIBRARY_SEARCH_SYSTEM32);
                if (dbghelp != nullptr) {
                    using WriteDumpProc = decltype(&MiniDumpWriteDump);
                    const FARPROC addr = GetProcAddress(dbghelp, "MiniDumpWriteDump");
                    WriteDumpProc writeDump = nullptr;
                    static_assert(sizeof(writeDump) == sizeof(addr));
                    std::memcpy(&writeDump, &addr, sizeof(writeDump));
                    if (writeDump != nullptr) {
                        MINIDUMP_EXCEPTION_INFORMATION mei{};
                        mei.ThreadId = GetCurrentThreadId();
                        mei.ExceptionPointers = exceptionInfo;
                        mei.ClientPointers = FALSE;
                        writeDump(GetCurrentProcess(), GetCurrentProcessId(), file,
                                  MiniDumpNormal, &mei, nullptr, nullptr);
                    }
                    FreeLibrary(dbghelp);
                }
                CloseHandle(file);
            }
            PruneCrashDumps(directory);
        }
    } catch (...) {
        // Never throw out of an unhandled-exception filter.
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    SetUnhandledExceptionFilter(&CrashExceptionFilter);
    std::wstring argument;
    if (GetSingleCommandLineArgument(argument)) {
        if (argument == L"--version") {
            WriteStandardOutput(L"WindowsMonitor " + std::wstring(wm::kVersion) + L"\n");
            return 0;
        }
        if (argument == L"--prepare-temperature") {
            std::wstring error;
            const std::wstring helper =
                wm::secure::IsCurrentProcessElevated()
                    ? wm::EnsureTemperaturePayload(&error)
                    : wm::EnsureTemperaturePayloadNonElevatedFallback(&error);
            if (helper.empty()) {
                WriteStandardOutput((error.empty() ? L"无法准备温度辅助进程" : error) + L"\n");
                return 1;
            }
            WriteStandardOutput(helper + L"\n");
            return 0;
        }
        if (argument == L"--prepare-vnt") {
            std::wstring error;
            const std::wstring service = wm::vnt::EnsureVntPayload(&error);
            if (service.empty()) {
                WriteStandardOutput((error.empty() ? L"无法准备 VNT 服务" : error) + L"\n");
                return 1;
            }
            WriteStandardOutput(service + L"\n");
            return 0;
        }
    }

    wm::EnablePerMonitorDpiAwareness();
    wm::App app(instance);
    return app.Run();
}
