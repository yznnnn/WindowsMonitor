#include "core/vnt_profile.h"

#include "core/json.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace wm {
namespace {

bool IsControl(wchar_t character) {
    const unsigned long code = static_cast<unsigned long>(character);
    return code < 0x20 || code == 0x7F;
}

bool HasControlOrQuote(const std::wstring& text) {
    for (const wchar_t character : text) {
        if (IsControl(character) || character == L'"') {
            return true;
        }
    }
    return false;
}

bool HasWhitespace(const std::wstring& text) {
    for (const wchar_t character : text) {
        if (character == L' ' || character == L'\t' || character == L'\r' ||
            character == L'\n') {
            return true;
        }
    }
    return false;
}

bool IsValidVntId(const std::wstring& id) {
    constexpr std::wstring_view kSuffix = L".toml";
    if (id.size() <= kSuffix.size() || id.size() > 80) {
        return false;
    }
    if (id.compare(id.size() - kSuffix.size(), kSuffix.size(), kSuffix) != 0) {
        return false;
    }
    if (id.find(L"..") != std::wstring::npos) {
        return false;
    }
    for (const wchar_t character : id) {
        const bool allowed = (character >= L'0' && character <= L'9') ||
                             (character >= L'a' && character <= L'z') ||
                             (character >= L'A' && character <= L'Z') || character == L'-' ||
                             character == L'_' || character == L'.';
        if (!allowed) {
            return false;
        }
    }
    return true;
}

bool IsValidIpv4Cidr(const std::wstring& text) {
    const std::size_t slash = text.find(L'/');
    const std::wstring address = slash == std::wstring::npos ? text : text.substr(0, slash);
    if (slash != std::wstring::npos) {
        const std::wstring prefix = text.substr(slash + 1);
        if (prefix.empty() || prefix.size() > 2) {
            return false;
        }
        for (const wchar_t character : prefix) {
            if (character < L'0' || character > L'9') {
                return false;
            }
        }
        const long value = std::wcstol(prefix.c_str(), nullptr, 10);
        if (value < 0 || value > 32) {
            return false;
        }
    }
    int dots = 0;
    int octet = -1;
    int digits = 0;
    for (const wchar_t character : address) {
        if (character >= L'0' && character <= L'9') {
            if (digits == 0) {
                octet = 0;
            }
            octet = octet * 10 + static_cast<int>(character - L'0');
            ++digits;
            if (digits > 3 || octet > 255) {
                return false;
            }
        } else if (character == L'.') {
            if (digits == 0) {
                return false;
            }
            ++dots;
            digits = 0;
        } else {
            return false;
        }
    }
    return dots == 3 && digits > 0;
}

VntProfileValidation Fail(std::wstring message) {
    VntProfileValidation result;
    result.ok = false;
    result.error = std::move(message);
    return result;
}

std::wstring TomlQuote(const std::wstring& text) {
    const std::string utf8 = WideToUtf8(text);
    std::string out;
    out.reserve(utf8.size() + 2);
    out.push_back('"');
    static constexpr char kHex[] = "0123456789abcdef";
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
            case '\t':
                out += "\\t";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\r':
                out += "\\r";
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
    out.push_back('"');
    return Utf8ToWide(out);
}

}  // namespace

std::wstring TrimVntText(const std::wstring& text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    const auto isSpace = [](wchar_t character) {
        return character == L' ' || character == L'\t' || character == L'\r' ||
               character == L'\n' || character == 0x3000;
    };
    while (begin < end && isSpace(text[begin])) {
        ++begin;
    }
    while (end > begin && isSpace(text[end - 1])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::vector<std::wstring> SplitVntServers(const std::wstring& text) {
    std::vector<std::wstring> servers;
    std::wstring current;
    const auto flush = [&]() {
        const std::wstring trimmed = TrimVntText(current);
        if (!trimmed.empty()) {
            servers.push_back(trimmed);
        }
        current.clear();
    };
    for (const wchar_t character : text) {
        if (character == L',' || character == L';' || character == L' ' ||
            character == L'\t' || character == L'\r' || character == L'\n') {
            flush();
        } else {
            current.push_back(character);
        }
    }
    flush();
    return servers;
}

std::wstring JoinVntServers(const std::vector<std::wstring>& servers) {
    std::wstring result;
    for (const std::wstring& server : servers) {
        if (server.empty()) {
            continue;
        }
        if (!result.empty()) {
            result += L", ";
        }
        result += server;
    }
    return result;
}

VntProfileValidation ValidateVntProfile(const VntProfile& profile) {
    if (!profile.id.empty() && !IsValidVntId(profile.id)) {
        return Fail(L"组网配置标识无效");
    }
    const std::wstring name = TrimVntText(profile.name);
    if (name.empty()) {
        return Fail(L"请输入显示名称");
    }
    if (name.size() > 40) {
        return Fail(L"显示名称过长");
    }
    if (HasControlOrQuote(name)) {
        return Fail(L"显示名称包含无效内容");
    }
    const std::wstring code = TrimVntText(profile.networkCode);
    if (code.empty()) {
        return Fail(L"请输入组网编号");
    }
    if (code.size() > 64) {
        return Fail(L"组网编号过长");
    }
    if (HasWhitespace(code) || HasControlOrQuote(code)) {
        return Fail(L"组网编号包含无效内容");
    }
    const std::wstring ip = TrimVntText(profile.ip);
    if (!ip.empty() && !IsValidIpv4Cidr(ip)) {
        return Fail(L"固定虚拟 IP 格式无效");
    }
    bool hasServer = false;
    for (const std::wstring& raw : profile.servers) {
        const std::wstring server = TrimVntText(raw);
        if (server.empty()) {
            continue;
        }
        hasServer = true;
        if (server.size() > 160) {
            return Fail(L"服务端地址过长");
        }
        if (HasWhitespace(server) || HasControlOrQuote(server)) {
            return Fail(L"服务端地址格式无效");
        }
    }
    if (!hasServer && ip.empty()) {
        return Fail(L"请输入服务端地址");
    }
    const std::wstring mtu = TrimVntText(profile.mtu);
    if (!mtu.empty()) {
        if (mtu.size() > 4) {
            return Fail(L"MTU 需为 576-1500 的整数");
        }
        for (const wchar_t character : mtu) {
            if (character < L'0' || character > L'9') {
                return Fail(L"MTU 需为 576-1500 的整数");
            }
        }
        const long value = std::wcstol(mtu.c_str(), nullptr, 10);
        if (value < 576 || value > 1500) {
            return Fail(L"MTU 需为 576-1500 的整数");
        }
    }
    if (profile.password.size() > 64) {
        return Fail(L"组网口令过长");
    }
    for (const wchar_t character : profile.password) {
        if (IsControl(character)) {
            return Fail(L"组网口令包含无效内容");
        }
    }
    if (profile.deviceName.size() > 64) {
        return Fail(L"设备名称过长");
    }
    for (const wchar_t character : profile.deviceName) {
        if (IsControl(character)) {
            return Fail(L"设备名称包含无效内容");
        }
    }
    VntProfileValidation result;
    result.ok = true;
    return result;
}

std::string SerializeVntProfileToml(const VntProfile& profile) {
    std::wstring text;
    text += L"config_name = " + TomlQuote(TrimVntText(profile.name)) + L"\n";
    text += L"network_code = " + TomlQuote(TrimVntText(profile.networkCode)) + L"\n";
    std::wstring serverList;
    for (const std::wstring& raw : profile.servers) {
        const std::wstring server = TrimVntText(raw);
        if (server.empty()) {
            continue;
        }
        if (!serverList.empty()) {
            serverList += L", ";
        }
        serverList += TomlQuote(server);
    }
    if (!serverList.empty()) {
        text += L"server = [" + serverList + L"]\n";
    }
    text += std::wstring(L"device_mode = \"") +
            (profile.mode == VntDeviceMode::No ? L"no" : L"tun") + L"\"\n";
    const std::wstring deviceName = TrimVntText(profile.deviceName);
    if (!deviceName.empty()) {
        text += L"device_name = " + TomlQuote(deviceName) + L"\n";
    }
    const std::wstring password = TrimVntText(profile.password);
    if (!password.empty()) {
        text += L"password = " + TomlQuote(password) + L"\n";
    }
    const std::wstring ip = TrimVntText(profile.ip);
    if (!ip.empty()) {
        text += L"ip = " + TomlQuote(ip) + L"\n";
    }
    const std::wstring mtu = TrimVntText(profile.mtu);
    if (!mtu.empty()) {
        text += L"mtu = " + mtu + L"\n";
    }
    return WideToUtf8(text);
}

std::string SerializeVntProfilesJson(const std::vector<VntProfile>& profiles) {
    JsonValue::Array items;
    items.reserve(profiles.size());
    for (const VntProfile& profile : profiles) {
        JsonValue::Array servers;
        servers.reserve(profile.servers.size());
        for (const std::wstring& server : profile.servers) {
            servers.push_back(JsonValue::MakeString(server));
        }
        JsonValue::Object members;
        members.emplace_back(L"id", JsonValue::MakeString(profile.id));
        members.emplace_back(L"name", JsonValue::MakeString(profile.name));
        members.emplace_back(L"servers", JsonValue::MakeArray(std::move(servers)));
        members.emplace_back(L"networkCode", JsonValue::MakeString(profile.networkCode));
        members.emplace_back(L"password", JsonValue::MakeString(profile.password));
        members.emplace_back(L"deviceName", JsonValue::MakeString(profile.deviceName));
        members.emplace_back(L"ip", JsonValue::MakeString(profile.ip));
        members.emplace_back(L"mtu", JsonValue::MakeString(profile.mtu));
        members.emplace_back(L"mode", JsonValue::MakeString(
                                          profile.mode == VntDeviceMode::No ? L"no" : L"tun"));
        members.emplace_back(L"autoConnect", JsonValue::MakeBool(profile.autoConnect));
        items.push_back(JsonValue::MakeObject(std::move(members)));
    }
    JsonValue::Object root;
    root.emplace_back(L"version", JsonValue::MakeNumber(1));
    root.emplace_back(L"profiles", JsonValue::MakeArray(std::move(items)));
    return JsonToUtf8(JsonValue::MakeObject(std::move(root)), true);
}

bool DeserializeVntProfilesJson(const std::string& utf8, std::vector<VntProfile>& out) {
    out.clear();
    if (utf8.empty()) {
        return true;
    }
    JsonValue root;
    if (!ParseJson(utf8, root) || !root.IsObject()) {
        return false;
    }
    const JsonValue* profiles = root.Find(L"profiles");
    if (profiles == nullptr || !profiles->IsArray()) {
        return false;
    }
    for (const JsonValue& item : profiles->Items()) {
        if (!item.IsObject()) {
            continue;
        }
        VntProfile profile;
        profile.id = item.GetString(L"id");
        if (!IsValidVntId(profile.id)) {
            continue;
        }
        const bool duplicate =
            std::find_if(out.begin(), out.end(), [&](const VntProfile& existing) {
                return existing.id == profile.id;
            }) != out.end();
        if (duplicate) {
            continue;
        }
        profile.name = item.GetString(L"name");
        if (const JsonValue* servers = item.Find(L"servers"); servers != nullptr) {
            for (const JsonValue& server : servers->Items()) {
                if (server.IsString() && !server.AsString().empty()) {
                    profile.servers.push_back(server.AsString());
                }
            }
        }
        profile.networkCode = item.GetString(L"networkCode");
        profile.password = item.GetString(L"password");
        profile.deviceName = item.GetString(L"deviceName");
        profile.ip = item.GetString(L"ip");
        profile.mtu = item.GetString(L"mtu");
        profile.mode =
            item.GetString(L"mode") == L"no" ? VntDeviceMode::No : VntDeviceMode::Tun;
        profile.autoConnect = item.GetBool(L"autoConnect", false);
        out.push_back(std::move(profile));
    }
    return true;
}

}  // namespace wm
