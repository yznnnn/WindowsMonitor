#include "platform/autostart.h"

#include "platform/win32_utils.h"

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <sddl.h>
#include <taskschd.h>

#include <cwchar>
#include <string>
#include <vector>

namespace wm {
namespace {

constexpr wchar_t kTaskName[] = L"WindowsMonitor";
constexpr wchar_t kLegacyRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kLegacyValueName[] = L"WindowsMonitor";

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    T* Get() const { return pointer_; }
    T* operator->() const { return pointer_; }
    T** Put() {
        Reset();
        return &pointer_;
    }
    bool Valid() const { return pointer_ != nullptr; }
    void Reset() {
        if (pointer_ != nullptr) {
            pointer_->Release();
            pointer_ = nullptr;
        }
    }

private:
    T* pointer_ = nullptr;
};

class ComScope {
public:
    ComScope() : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComScope() {
        if (SUCCEEDED(result_)) {
            CoUninitialize();
        }
    }

    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

    bool ok() const { return SUCCEEDED(result_); }

private:
    HRESULT result_;
};

class Bstr {
public:
    explicit Bstr(const wchar_t* text) : value_(SysAllocString(text)) {}
    explicit Bstr(const std::wstring& text)
        : value_(SysAllocStringLen(text.data(), static_cast<UINT>(text.size()))) {}
    ~Bstr() { SysFreeString(value_); }

    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;

    BSTR get() const { return value_; }

private:
    BSTR value_ = nullptr;
};

VARIANT MakeStringVariant(const std::wstring& text) {
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_BSTR;
    value.bstrVal = SysAllocStringLen(text.data(), static_cast<UINT>(text.size()));
    if (value.bstrVal == nullptr) {
        value.vt = VT_EMPTY;
    }
    return value;
}

std::wstring CurrentUserSidString() {
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE) {
        return {};
    }

    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    if (needed == 0) {
        CloseHandle(token);
        return {};
    }

    std::vector<unsigned char> buffer(needed);
    const BOOL got = GetTokenInformation(token, TokenUser, buffer.data(), needed, &needed);
    CloseHandle(token);
    if (got == FALSE) {
        return {};
    }

    const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
    LPWSTR sidText = nullptr;
    if (ConvertSidToStringSidW(user->User.Sid, &sidText) == FALSE || sidText == nullptr) {
        return {};
    }
    std::wstring result(sidText);
    LocalFree(sidText);
    return result;
}

std::wstring BuildTaskSecurityDescriptor() {
    // Only SYSTEM and Administrators may modify the task. Granting the user
    // FA on a TASK_RUNLEVEL_HIGHEST task would let a non-elevated process edit
    // IExecAction and bypass UAC. 0x1200A9 grants read/execute only.
    std::wstring sddl = L"D:(A;;FA;;;SY)(A;;FA;;;BA)";
    const std::wstring sid = CurrentUserSidString();
    if (!sid.empty()) {
        sddl += L"(A;;0x1200A9;;;" + sid + L")";
    }
    return sddl;
}

bool AccountOrSidMatches(const std::wstring& value, const std::wstring& sidText) {
    if (value.empty() || sidText.empty()) {
        return false;
    }
    if (_wcsicmp(value.c_str(), sidText.c_str()) == 0) {
        return true;
    }

    DWORD sidBytes = 0;
    DWORD domainChars = 0;
    SID_NAME_USE use = SidTypeInvalid;
    LookupAccountNameW(nullptr, value.c_str(), nullptr, &sidBytes, nullptr, &domainChars, &use);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || sidBytes == 0) {
        return false;
    }
    std::vector<unsigned char> sidBuffer(sidBytes);
    std::vector<wchar_t> domainBuffer(domainChars > 0 ? domainChars : 1);
    if (LookupAccountNameW(nullptr, value.c_str(), sidBuffer.data(), &sidBytes,
                           domainBuffer.data(), &domainChars, &use) == FALSE) {
        return false;
    }

    LPWSTR resolved = nullptr;
    if (ConvertSidToStringSidW(reinterpret_cast<PSID>(sidBuffer.data()), &resolved) == FALSE ||
        resolved == nullptr) {
        return false;
    }
    const bool match = _wcsicmp(resolved, sidText.c_str()) == 0;
    LocalFree(resolved);
    return match;
}

bool TaskOwnedByCurrentUser(IRegisteredTask* task, const std::wstring& sid) {
    if (task == nullptr || sid.empty()) {
        return false;
    }
    ComPtr<ITaskDefinition> definition;
    if (FAILED(task->get_Definition(definition.Put()))) {
        return false;
    }
    ComPtr<IPrincipal> principal;
    if (FAILED(definition->get_Principal(principal.Put()))) {
        return false;
    }
    BSTR userId = nullptr;
    if (FAILED(principal->get_UserId(&userId)) || userId == nullptr) {
        if (userId != nullptr) {
            SysFreeString(userId);
        }
        return false;
    }
    const bool match = AccountOrSidMatches(std::wstring(userId), sid);
    SysFreeString(userId);
    return match;
}

bool ConnectTaskService(ComPtr<ITaskService>& service, ComPtr<ITaskFolder>& folder) {
    const HRESULT create = CoCreateInstance(
        CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService,
        reinterpret_cast<void**>(service.Put()));
    if (FAILED(create)) {
        return false;
    }

    VARIANT empty;
    VariantInit(&empty);
    const HRESULT connect = service->Connect(empty, empty, empty, empty);
    VariantClear(&empty);
    if (FAILED(connect)) {
        return false;
    }

    Bstr rootPath(L"\\");
    return SUCCEEDED(service->GetFolder(rootPath.get(), folder.Put()));
}

bool TaskActiveForCurrentExecutable(IRegisteredTask* task) {
    const std::wstring sid = CurrentUserSidString();
    if (!TaskOwnedByCurrentUser(task, sid)) {
        return false;
    }

    VARIANT_BOOL enabled = VARIANT_FALSE;
    if (FAILED(task->get_Enabled(&enabled)) || enabled != VARIANT_TRUE) {
        return false;
    }

    ComPtr<ITaskDefinition> definition;
    if (FAILED(task->get_Definition(definition.Put()))) {
        return false;
    }

    ComPtr<IPrincipal> principal;
    if (FAILED(definition->get_Principal(principal.Put()))) {
        return false;
    }
    TASK_RUNLEVEL_TYPE runLevel = TASK_RUNLEVEL_LUA;
    if (FAILED(principal->get_RunLevel(&runLevel)) || runLevel != TASK_RUNLEVEL_HIGHEST) {
        return false;
    }

    ComPtr<IActionCollection> actions;
    if (FAILED(definition->get_Actions(actions.Put()))) {
        return false;
    }
    LONG count = 0;
    if (FAILED(actions->get_Count(&count)) || count < 1) {
        return false;
    }

    ComPtr<IAction> action;
    if (FAILED(actions->get_Item(1, action.Put()))) {
        return false;
    }

    ComPtr<IExecAction> exec;
    if (FAILED(action->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(exec.Put())))) {
        return false;
    }
    BSTR path = nullptr;
    if (FAILED(exec->get_Path(&path)) || path == nullptr) {
        return false;
    }
    const std::wstring taskPath(path);
    SysFreeString(path);

    const std::wstring modulePath = GetModulePath();
    return !modulePath.empty() && _wcsicmp(taskPath.c_str(), modulePath.c_str()) == 0;
}

bool CreateOrUpdateTask(ITaskService* service, ITaskFolder* folder) {
    const std::wstring user = CurrentUserSidString();
    const std::wstring modulePath = GetModulePath();
    if (user.empty() || modulePath.empty()) {
        return false;
    }

    // Never silently overwrite another user's task under the shared name.
    ComPtr<IRegisteredTask> existing;
    Bstr taskNameBstr(kTaskName);
    if (SUCCEEDED(folder->GetTask(taskNameBstr.get(), existing.Put())) &&
        !TaskOwnedByCurrentUser(existing.Get(), user)) {
        return false;
    }

    ComPtr<ITaskDefinition> definition;
    if (FAILED(service->NewTask(0, definition.Put()))) {
        return false;
    }

    ComPtr<IRegistrationInfo> registration;
    if (SUCCEEDED(definition->get_RegistrationInfo(registration.Put()))) {
        Bstr author(user);
        Bstr description(L"登录后以最高权限启动 WindowsMonitor 托盘监控");
        registration->put_Author(author.get());
        registration->put_Description(description.get());
    }

    ComPtr<ITaskSettings> settings;
    if (FAILED(definition->get_Settings(settings.Put()))) {
        return false;
    }
    settings->put_StartWhenAvailable(VARIANT_FALSE);
    settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
    settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
    Bstr timeLimit(L"PT0S");
    settings->put_ExecutionTimeLimit(timeLimit.get());

    ComPtr<ITriggerCollection> triggers;
    if (FAILED(definition->get_Triggers(triggers.Put()))) {
        return false;
    }
    ComPtr<ITrigger> trigger;
    if (FAILED(triggers->Create(TASK_TRIGGER_LOGON, trigger.Put()))) {
        return false;
    }
    ComPtr<ILogonTrigger> logonTrigger;
    if (FAILED(trigger->QueryInterface(IID_ILogonTrigger,
                                       reinterpret_cast<void**>(logonTrigger.Put())))) {
        return false;
    }
    Bstr triggerId(L"WindowsMonitorLogon");
    Bstr delay(L"PT03S");
    logonTrigger->put_Id(triggerId.get());
    logonTrigger->put_Delay(delay.get());
    logonTrigger->put_Enabled(VARIANT_TRUE);
    Bstr triggerUser(user);
    logonTrigger->put_UserId(triggerUser.get());

    ComPtr<IActionCollection> actions;
    if (FAILED(definition->get_Actions(actions.Put()))) {
        return false;
    }
    ComPtr<IAction> action;
    if (FAILED(actions->Create(TASK_ACTION_EXEC, action.Put()))) {
        return false;
    }
    ComPtr<IExecAction> exec;
    if (FAILED(action->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(exec.Put())))) {
        return false;
    }
    Bstr executable(modulePath);
    if (FAILED(exec->put_Path(executable.get()))) {
        return false;
    }

    ComPtr<IPrincipal> principal;
    if (FAILED(definition->get_Principal(principal.Put()))) {
        return false;
    }
    Bstr principalUser(user);
    if (FAILED(principal->put_UserId(principalUser.get()))) {
        return false;
    }
    principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
    principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST);

    VARIANT userVariant = MakeStringVariant(user);
    VARIANT password;
    VariantInit(&password);
    VARIANT sddlVariant = MakeStringVariant(BuildTaskSecurityDescriptor());
    ComPtr<IRegisteredTask> registered;
    Bstr taskName(taskNameBstr.get());
    const HRESULT registeredResult = folder->RegisterTaskDefinition(
        taskName.get(), definition.Get(), TASK_CREATE_OR_UPDATE, userVariant, password,
        TASK_LOGON_INTERACTIVE_TOKEN, sddlVariant, registered.Put());
    VariantClear(&userVariant);
    VariantClear(&sddlVariant);
    if (FAILED(registeredResult)) {
        return false;
    }
    if (registered.Valid()) {
        registered->put_Enabled(VARIANT_TRUE);
    }
    return true;
}

void RemoveLegacyRunValue() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kLegacyRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return;
    }
    RegDeleteValueW(key, kLegacyValueName);
    RegCloseKey(key);
}

}  // namespace

bool IsAutostartEnabled() {
    ComScope com;
    if (!com.ok()) {
        return false;
    }

    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!ConnectTaskService(service, folder)) {
        return false;
    }

    ComPtr<IRegisteredTask> task;
    Bstr taskName(kTaskName);
    if (FAILED(folder->GetTask(taskName.get(), task.Put()))) {
        return false;
    }
    return TaskActiveForCurrentExecutable(task.Get());
}

bool SetAutostartEnabled(bool enabled) {
    ComScope com;
    if (!com.ok()) {
        return false;
    }

    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    if (!ConnectTaskService(service, folder)) {
        return false;
    }

    bool success = false;
    if (enabled) {
        success = CreateOrUpdateTask(service.Get(), folder.Get());
    } else {
        const std::wstring sid = CurrentUserSidString();
        ComPtr<IRegisteredTask> existing;
        Bstr taskName(kTaskName);
        const HRESULT found = folder->GetTask(taskName.get(), existing.Put());
        if (found == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) {
            success = true;
        } else if (SUCCEEDED(found)) {
            if (TaskOwnedByCurrentUser(existing.Get(), sid)) {
                const HRESULT removed = folder->DeleteTask(taskName.get(), 0);
                success = SUCCEEDED(removed) ||
                          removed == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
            } else {
                // Another user's task is not this user's autostart entry.
                success = true;
            }
        }
    }

    if (success) {
        // The old HKCU Run value cannot start an elevated executable at logon.
        RemoveLegacyRunValue();
    }
    return success;
}

}  // namespace wm
