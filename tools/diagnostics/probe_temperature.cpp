#include "core/temperature_client.h"

#include <windows.h>

#include <cstdio>
#include <string>

namespace {

std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr,
                                         nullptr);
    if (size <= 1) {
        return {};
    }
    std::string result(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, result.data(), size - 1, nullptr, nullptr);
    return result;
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    wm::TemperatureClient client;
    if (!client.Start(false)) {
        const wm::TemperatureState state = client.Latest();
        std::printf("start failed: %s\n", ToUtf8(state.status).c_str());
        return 1;
    }
    Sleep(3500);
    const wm::TemperatureState state = client.Latest();
    std::printf("connected=%d elevated=%d status=%s readings=%zu\n",
                state.connected ? 1 : 0, state.elevated ? 1 : 0,
                ToUtf8(state.status).c_str(), state.readings.size());
    for (const wm::TemperatureReading& reading : state.readings) {
        std::printf("%s | %s | %s | %.2f C\n", ToUtf8(reading.category).c_str(),
                    ToUtf8(reading.hardware).c_str(), ToUtf8(reading.sensor).c_str(),
                    reading.celsius);
    }
    client.Stop();
    return 0;
}
