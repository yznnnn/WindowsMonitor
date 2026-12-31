#pragma once

#include "core/json.h"

#include <string>
#include <vector>

namespace wm::vnt {

struct VntApiResult {
    bool ok = false;      // true when the API envelope code == 0
    int code = 0;         // business code from the envelope, or -1 on transport errors
    std::wstring message; // envelope msg or a local transport error description
    JsonValue data;
};

struct VntInstanceSummary {
    std::wstring fileName;
    std::wstring configName;
    std::wstring status;  // "starting" / "running" / "stopped"
};

struct VntConfigSummary {
    std::wstring fileName;
    std::wstring configName;
};

struct VntInfo {
    std::wstring name;
    std::wstring ip;
    int prefixLen = 0;
    int onlineClients = 0;
    int offlineClients = 0;
    int directClients = 0;
    int rttMs = -1;
    bool serverConnected = false;
    std::wstring natType;
    std::wstring networkCode;
    std::wstring currentConfigName;
    std::wstring currentConfigFile;
    bool encrypted = false;
    bool configChanged = false;
};

struct VntLogLine {
    std::wstring level;
    std::wstring message;
    std::wstring time;
};

// Pure parsing helpers (unit-tested with fixtures captured from vnt2_web).
VntApiResult ParseVntEnvelope(const std::string& body);
bool ParseVntInfo(const JsonValue& data, VntInfo& info);
bool ParseVntInstanceList(const JsonValue& data, std::vector<VntInstanceSummary>& out);
bool ParseVntConfigList(const JsonValue& data, std::vector<VntConfigSummary>& out);
bool ParseVntLogList(const JsonValue& data, std::vector<VntLogLine>& out);

// Loopback HTTP client for vnt2_web's /api/*. Every request carries the
// per-launch bearer token; all calls are blocking and must stay off the UI
// thread. An instance is only used by one thread at a time.
class VntApi {
public:
    VntApi(std::wstring host, unsigned short port, std::wstring token);

    VntApiResult Version(std::wstring* version = nullptr);
    VntApiResult Instances(std::vector<VntInstanceSummary>& out);
    VntApiResult ConfigList(std::vector<VntConfigSummary>& out);
    VntApiResult SaveConfig(const std::wstring& fileName, const std::string& tomlUtf8);
    VntApiResult DeleteConfig(const std::wstring& fileName);
    VntApiResult Start(const std::wstring& fileName);
    VntApiResult Stop(const std::wstring& fileName);
    VntApiResult Restart(const std::wstring& fileName);
    VntApiResult Dismiss(const std::wstring& fileName);
    VntApiResult StartStatus(const std::wstring& fileName, std::wstring& status);
    VntApiResult Info(const std::wstring& fileName, VntInfo& info);
    VntApiResult Logs(const std::wstring& fileName, std::vector<VntLogLine>& out);

private:
    VntApiResult Request(const wchar_t* method, const std::wstring& path,
                         const std::string* body);
    VntApiResult RequestFileAction(const wchar_t* method, const wchar_t* endpoint,
                                   const std::wstring& fileName, bool needsBody);

    std::wstring host_;
    unsigned short port_ = 0;
    std::wstring token_;
};

}  // namespace wm::vnt
