#include "vnt/vnt_api.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <string>
#include <utility>

namespace wm::vnt {
namespace {

constexpr std::size_t kMaxResponseBytes = 4 * 1024 * 1024;

std::wstring FormatWinHttpError(const wchar_t* what, DWORD code) {
    return std::wstring(what) + L"（错误 " + std::to_wstring(static_cast<unsigned long>(code)) +
           L"）";
}

std::string JsonEscapeString(const std::string& utf8) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(utf8.size() + 16);
    for (const char raw : utf8) {
        const unsigned char byte = static_cast<unsigned char>(raw);
        switch (raw) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (byte < 0x20 || byte == 0x7F) {
                    out += "\\u00";
                    out.push_back(kHex[(byte >> 4) & 0xF]);
                    out.push_back(kHex[byte & 0xF]);
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    return out;
}

struct InternetHandle {
    HINTERNET value = nullptr;
    InternetHandle() = default;
    explicit InternetHandle(HINTERNET handle) : value(handle) {}
    ~InternetHandle() {
        if (value != nullptr) {
            WinHttpCloseHandle(value);
        }
    }
    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;
};

VntApiResult TransportError(std::wstring message) {
    VntApiResult result;
    result.ok = false;
    result.code = -1;
    result.message = std::move(message);
    return result;
}

}  // namespace

VntApiResult ParseVntEnvelope(const std::string& body) {
    VntApiResult result;
    JsonValue root;
    if (!ParseJson(body, root) || !root.IsObject()) {
        result.ok = false;
        result.code = -1;
        result.message = L"VNT 服务响应无法解析";
        return result;
    }
    result.code = root.GetInt(L"code", -1);
    result.message = root.GetString(L"msg");
    if (const JsonValue* data = root.Find(L"data"); data != nullptr) {
        result.data = *data;
    }
    result.ok = result.code == 0;
    return result;
}

bool ParseVntInfo(const JsonValue& data, VntInfo& info) {
    if (!data.IsObject()) {
        return false;
    }
    info = VntInfo{};
    info.name = data.GetString(L"name");
    info.ip = data.GetString(L"ip");
    info.prefixLen = data.GetInt(L"prefix_len", 0);
    info.onlineClients = data.GetInt(L"online_client_num", 0);
    info.offlineClients = data.GetInt(L"offline_client_num", 0);
    info.directClients = data.GetInt(L"direct_client_num", 0);
    info.natType = data.GetString(L"nat_type");
    info.networkCode = data.GetString(L"network_code");
    info.currentConfigName = data.GetString(L"current_config_name");
    info.currentConfigFile = data.GetString(L"current_config_file");
    info.encrypted = data.GetBool(L"encrypt", false);
    info.configChanged = data.GetBool(L"config_changed", false);
    if (const JsonValue* servers = data.Find(L"server_info");
        servers != nullptr && servers->IsArray()) {
        for (const JsonValue& server : servers->Items()) {
            if (!server.IsObject() || !server.GetBool(L"connected", false)) {
                continue;
            }
            info.serverConnected = true;
            const int rtt = server.GetInt(L"server_rtt", -1);
            if (rtt >= 0 && (info.rttMs < 0 || rtt < info.rttMs)) {
                info.rttMs = rtt;
            }
        }
    }
    return true;
}

bool ParseVntInstanceList(const JsonValue& data, std::vector<VntInstanceSummary>& out) {
    out.clear();
    if (!data.IsArray()) {
        return false;
    }
    for (const JsonValue& item : data.Items()) {
        if (!item.IsObject()) {
            continue;
        }
        VntInstanceSummary summary;
        summary.fileName = item.GetString(L"file_name");
        summary.configName = item.GetString(L"config_name");
        summary.status = item.GetString(L"status");
        if (!summary.fileName.empty()) {
            out.push_back(std::move(summary));
        }
    }
    return true;
}

bool ParseVntConfigList(const JsonValue& data, std::vector<VntConfigSummary>& out) {
    out.clear();
    if (!data.IsArray()) {
        return false;
    }
    for (const JsonValue& item : data.Items()) {
        if (!item.IsObject()) {
            continue;
        }
        VntConfigSummary summary;
        summary.fileName = item.GetString(L"file_name");
        summary.configName = item.GetString(L"config_name");
        if (!summary.fileName.empty()) {
            out.push_back(std::move(summary));
        }
    }
    return true;
}

bool ParseVntLogList(const JsonValue& data, std::vector<VntLogLine>& out) {
    out.clear();
    if (!data.IsArray()) {
        return false;
    }
    for (const JsonValue& item : data.Items()) {
        if (!item.IsObject()) {
            continue;
        }
        VntLogLine line;
        line.level = item.GetString(L"level");
        line.message = item.GetString(L"message");
        line.time = item.GetString(L"time");
        out.push_back(std::move(line));
    }
    return true;
}

VntApi::VntApi(std::wstring host, unsigned short port, std::wstring token)
    : host_(std::move(host)), port_(port), token_(std::move(token)) {}

VntApiResult VntApi::Request(const wchar_t* method, const std::wstring& path,
                             const std::string* body) {
    InternetHandle session(WinHttpOpen(L"WindowsMonitor/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (session.value == nullptr) {
        return TransportError(FormatWinHttpError(L"无法初始化 VNT 服务连接", GetLastError()));
    }
    WinHttpSetTimeouts(session.value, 2000, 2000, 2000, 4000);
    InternetHandle connection(
        WinHttpConnect(session.value, host_.c_str(), port_, 0));
    if (connection.value == nullptr) {
        return TransportError(FormatWinHttpError(L"无法连接 VNT 服务", GetLastError()));
    }
    InternetHandle request(WinHttpOpenRequest(connection.value, method, path.c_str(), nullptr,
                                              WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                              0));
    if (request.value == nullptr) {
        return TransportError(FormatWinHttpError(L"无法创建 VNT 服务请求", GetLastError()));
    }
    std::wstring headers = L"Authorization: Bearer " + token_ + L"\r\n";
    if (body != nullptr) {
        headers += L"Content-Type: application/json; charset=utf-8\r\n";
    }
    if (WinHttpAddRequestHeaders(request.value, headers.c_str(), static_cast<DWORD>(headers.size()),
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE) == FALSE) {
        return TransportError(FormatWinHttpError(L"无法设置 VNT 服务请求头", GetLastError()));
    }
    const DWORD bodySize = body != nullptr ? static_cast<DWORD>(body->size()) : 0;
    if (WinHttpSendRequest(request.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                           body != nullptr ? const_cast<char*>(body->data()) : nullptr, bodySize,
                           bodySize, 0) == FALSE) {
        return TransportError(FormatWinHttpError(L"VNT 服务请求发送失败", GetLastError()));
    }
    if (WinHttpReceiveResponse(request.value, nullptr) == FALSE) {
        return TransportError(FormatWinHttpError(L"VNT 服务未响应", GetLastError()));
    }
    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (WinHttpQueryHeaders(request.value,
                            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize,
                            WINHTTP_NO_HEADER_INDEX) == FALSE) {
        return TransportError(FormatWinHttpError(L"无法读取 VNT 服务状态", GetLastError()));
    }
    std::string responseBody;
    char buffer[8192];
    for (;;) {
        DWORD read = 0;
        if (WinHttpReadData(request.value, buffer, sizeof(buffer), &read) == FALSE) {
            return TransportError(FormatWinHttpError(L"读取 VNT 服务响应失败", GetLastError()));
        }
        if (read == 0) {
            break;
        }
        responseBody.append(buffer, read);
        if (responseBody.size() > kMaxResponseBytes) {
            return TransportError(L"VNT 服务响应过大");
        }
    }
    if (statusCode == 401) {
        VntApiResult denied = ParseVntEnvelope(responseBody);
        denied.ok = false;
        denied.code = -1;
        if (denied.message.empty()) {
            denied.message = L"VNT 服务访问受限（HTTP 401）";
        }
        return denied;
    }
    if (statusCode != 200) {
        VntApiResult failure = ParseVntEnvelope(responseBody);
        failure.ok = false;
        if (failure.message.empty()) {
            failure.message = L"VNT 服务响应异常（HTTP " + std::to_wstring(statusCode) + L"）";
        }
        return failure;
    }
    return ParseVntEnvelope(responseBody);
}

VntApiResult VntApi::RequestFileAction(const wchar_t* method, const wchar_t* endpoint,
                                       const std::wstring& fileName, bool needsBody) {
    std::wstring path = std::wstring(L"/api/") + endpoint;
    if (wcscmp(method, L"GET") == 0 || wcscmp(method, L"DELETE") == 0) {
        path += L"?file_name=" + fileName;
        return Request(method, path, nullptr);
    }
    if (needsBody) {
        const std::string body =
            "{\"file_name\":\"" + JsonEscapeString(WideToUtf8(fileName)) + "\"}";
        return Request(method, path, &body);
    }
    return Request(method, path, nullptr);
}

VntApiResult VntApi::Version(std::wstring* version) {
    VntApiResult result = Request(L"GET", L"/api/version", nullptr);
    if (result.ok && version != nullptr) {
        *version = result.data.AsString();
    }
    return result;
}

VntApiResult VntApi::Instances(std::vector<VntInstanceSummary>& out) {
    VntApiResult result = Request(L"GET", L"/api/instances", nullptr);
    if (result.ok && !ParseVntInstanceList(result.data, out)) {
        result.ok = false;
        result.message = L"VNT 实例列表格式无效";
    }
    return result;
}

VntApiResult VntApi::ConfigList(std::vector<VntConfigSummary>& out) {
    VntApiResult result = Request(L"GET", L"/api/config/list", nullptr);
    if (result.ok && !ParseVntConfigList(result.data, out)) {
        result.ok = false;
        result.message = L"VNT 配置列表格式无效";
    }
    return result;
}

VntApiResult VntApi::SaveConfig(const std::wstring& fileName, const std::string& tomlUtf8) {
    const std::string body = "{\"file_name\":\"" + JsonEscapeString(WideToUtf8(fileName)) +
                             "\",\"config\":\"" + JsonEscapeString(tomlUtf8) + "\"}";
    return Request(L"POST", L"/api/config", &body);
}

VntApiResult VntApi::DeleteConfig(const std::wstring& fileName) {
    return RequestFileAction(L"DELETE", L"config", fileName, false);
}

VntApiResult VntApi::Start(const std::wstring& fileName) {
    return RequestFileAction(L"POST", L"start", fileName, true);
}

VntApiResult VntApi::Stop(const std::wstring& fileName) {
    return RequestFileAction(L"POST", L"stop", fileName, true);
}

VntApiResult VntApi::Restart(const std::wstring& fileName) {
    return RequestFileAction(L"POST", L"restart", fileName, true);
}

VntApiResult VntApi::Dismiss(const std::wstring& fileName) {
    return RequestFileAction(L"DELETE", L"instance", fileName, false);
}

VntApiResult VntApi::StartStatus(const std::wstring& fileName, std::wstring& status) {
    VntApiResult result = RequestFileAction(L"GET", L"start/status", fileName, false);
    if (result.ok) {
        status = result.data.GetString(L"status");
        if (status.empty()) {
            result.ok = false;
            result.message = L"VNT 启动状态格式无效";
        }
    }
    return result;
}

VntApiResult VntApi::Info(const std::wstring& fileName, VntInfo& info) {
    VntApiResult result = RequestFileAction(L"GET", L"info", fileName, false);
    if (result.ok && !ParseVntInfo(result.data, info)) {
        result.ok = false;
        result.message = L"VNT 实例信息格式无效";
    }
    return result;
}

VntApiResult VntApi::Logs(const std::wstring& fileName, std::vector<VntLogLine>& out) {
    VntApiResult result = RequestFileAction(L"GET", L"instance/logs", fileName, false);
    if (result.ok && !ParseVntLogList(result.data, out)) {
        result.ok = false;
        result.message = L"VNT 日志格式无效";
    }
    return result;
}

}  // namespace wm::vnt
