#include "core/metrics.h"
#include "core/latest_value.h"
#include "core/details.h"
#include "core/temperature_payload.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>

namespace {

int failures = 0;

void Expect(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

bool NearlyEqual(double a, double b, double epsilon = 0.0001) {
    return std::fabs(a - b) <= epsilon;
}

std::string Utf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0, nullptr,
                                           nullptr);
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                        length, nullptr, nullptr);
    return result;
}

void TestCpuUsage() {
    const wm::CpuTimes previous{100, 200, 100};
    const wm::CpuTimes current{200, 400, 200};
    double usage = -1.0;
    Expect(wm::ComputeCpuUsage(previous, current, usage), "CPU usage should be computable");
    Expect(NearlyEqual(usage, 66.6666667), "CPU usage should account for idle inside kernel time");

    double zeroDeltaUsage = -1.0;
    Expect(!wm::ComputeCpuUsage(previous, previous, zeroDeltaUsage),
           "zero CPU delta should not be treated as a valid sample");

    const wm::CpuTimes wrapped{100, 200, 100};
    const wm::CpuTimes afterWrap{50, 150, 100};
    double wrappedUsage = 0.0;
    Expect(!wm::ComputeCpuUsage(wrapped, afterWrap, wrappedUsage),
           "counter wrap/regression should be rejected");

    // All time spent idle must produce zero usage; all time busy must produce 100%.
    double idleUsage = -1.0;
    Expect(wm::ComputeCpuUsage({0, 0, 0}, {100, 100, 0}, idleUsage),
           "idle-only sample should be valid");
    Expect(NearlyEqual(idleUsage, 0.0), "idle-only sample should be zero percent");

    double busyUsage = -1.0;
    Expect(wm::ComputeCpuUsage({0, 0, 0}, {0, 100, 0}, busyUsage),
           "busy-only sample should be valid");
    Expect(NearlyEqual(busyUsage, 100.0), "busy-only sample should be 100 percent");
}

void TestMemoryUsage() {
    Expect(NearlyEqual(wm::ComputeMemoryUsagePercent(1000, 250), 75.0),
           "memory usage should be total minus available");
    Expect(NearlyEqual(wm::ComputeMemoryUsagePercent(1000, 1000), 0.0),
           "all-available memory should be zero percent");
    Expect(NearlyEqual(wm::ComputeMemoryUsagePercent(0, 0), 0.0),
           "zero total memory should be guarded");
}

void TestNetworkRate() {
    double receive = -1.0;
    double transmit = -1.0;
    Expect(wm::ComputeNetworkRate(1000, 2000, 3000, 6000, 2.0, receive, transmit),
           "network rate should be computable from counter deltas");
    Expect(NearlyEqual(receive, 1000.0), "network receive rate should use elapsed time");
    Expect(NearlyEqual(transmit, 2000.0), "network transmit rate should use elapsed time");

    Expect(wm::ComputeNetworkRate(100, 200, 100, 200, 1.0, receive, transmit),
           "zero byte delta should be a valid zero rate");
    Expect(NearlyEqual(receive, 0.0) && NearlyEqual(transmit, 0.0),
           "zero byte delta should produce zero rates");

    const std::uint64_t high = std::uint64_t{1} << 63;
    Expect(wm::ComputeNetworkRate(high, high, high + 2048, high + 4096, 2.0, receive, transmit),
           "64-bit counters above 2^63 should remain valid");
    Expect(NearlyEqual(receive, 1024.0) && NearlyEqual(transmit, 2048.0),
           "64-bit counter deltas should be computed without overflow");

    const double untouchedReceive = 123.0;
    const double untouchedTransmit = 456.0;
    receive = untouchedReceive;
    transmit = untouchedTransmit;
    Expect(!wm::ComputeNetworkRate(1000, 2000, 999, 2001, 1.0, receive, transmit),
           "a receive counter reset should invalidate the sample");
    Expect(!wm::ComputeNetworkRate(1000, 2000, 1001, 1999, 1.0, receive, transmit),
           "a transmit counter reset should invalidate the sample");
    Expect(!wm::ComputeNetworkRate(1000, 2000, 1001, 2001, 0.0, receive, transmit),
           "zero elapsed time should invalidate the sample");
    Expect(!wm::ComputeNetworkRate(1000, 2000, 1001, 2001,
                                   std::numeric_limits<double>::quiet_NaN(), receive, transmit),
           "NaN elapsed time should invalidate the sample");
    Expect(!wm::ComputeNetworkRate(1000, 2000, 1001, 2001,
                                   std::numeric_limits<double>::infinity(), receive, transmit),
           "infinite elapsed time should invalidate the sample");
    Expect(receive == untouchedReceive && transmit == untouchedTransmit,
           "an invalid network sample should not overwrite output rates");
}

void TestAggregateNetworkRates() {
    std::vector<wm::NetworkInterfaceSample> networks(4);
    networks[0].connected = true;
    networks[0].ratesValid = true;
    networks[0].receiveBytesPerSecond = 100.0;
    networks[0].transmitBytesPerSecond = 50.0;
    networks[1].connected = true;
    networks[1].ratesValid = true;
    networks[1].receiveBytesPerSecond = 200.0;
    networks[1].transmitBytesPerSecond = 75.0;
    networks[2].connected = false;
    networks[2].ratesValid = true;
    networks[2].receiveBytesPerSecond = 1000.0;
    networks[2].transmitBytesPerSecond = 1000.0;
    networks[3].connected = true;
    networks[3].ratesValid = false;
    networks[3].receiveBytesPerSecond = 500.0;
    networks[3].transmitBytesPerSecond = 500.0;

    const wm::NetworkRateSummary summary = wm::AggregateNetworkRates(networks);
    Expect(summary.valid, "connected adapters with valid rates should aggregate");
    Expect(NearlyEqual(summary.receiveBytesPerSecond, 300.0),
           "aggregate receive rate should sum valid connected adapters");
    Expect(NearlyEqual(summary.transmitBytesPerSecond, 125.0),
           "aggregate transmit rate should sum valid connected adapters");

    std::vector<wm::NetworkInterfaceSample> pending(2);
    pending[0].connected = true;
    pending[1].connected = false;
    pending[1].ratesValid = true;
    pending[1].receiveBytesPerSecond = 42.0;
    const wm::NetworkRateSummary unavailable = wm::AggregateNetworkRates(pending);
    Expect(!unavailable.valid, "no connected adapter with a valid rate should be unavailable");
    Expect(NearlyEqual(unavailable.receiveBytesPerSecond, 0.0) &&
               NearlyEqual(unavailable.transmitBytesPerSecond, 0.0),
           "unavailable aggregate should not expose stale or disconnected rates");

    Expect(!wm::AggregateNetworkRates({}).valid,
           "an empty adapter list should not produce a zero rate");
}

void TestAggregateNetworkRatesPrefersHardware() {
    std::vector<wm::NetworkInterfaceSample> networks(3);
    networks[0].connected = true;
    networks[0].ratesValid = true;
    networks[0].hardware = true;
    networks[0].receiveBytesPerSecond = 1000.0;
    networks[0].transmitBytesPerSecond = 100.0;
    // A tunnel mirrors the same bytes at the physical adapter underneath.
    networks[1].connected = true;
    networks[1].ratesValid = true;
    networks[1].receiveBytesPerSecond = 900.0;
    networks[1].transmitBytesPerSecond = 90.0;
    networks[2].connected = true;
    networks[2].ratesValid = true;
    networks[2].receiveBytesPerSecond = 50.0;
    networks[2].transmitBytesPerSecond = 5.0;

    const wm::NetworkRateSummary physical = wm::AggregateNetworkRates(networks);
    Expect(physical.valid, "a connected physical adapter should aggregate");
    Expect(NearlyEqual(physical.receiveBytesPerSecond, 1000.0),
           "aggregate should not double count tunnel traffic");
    Expect(NearlyEqual(physical.transmitBytesPerSecond, 100.0),
           "aggregate transmit should not double count tunnel traffic");

    // With no hardware adapter (for example a VM) the old all-adapter
    // behaviour remains.
    networks[0].hardware = false;
    const wm::NetworkRateSummary virtualOnly = wm::AggregateNetworkRates(networks);
    Expect(virtualOnly.valid, "virtual-only machines should still aggregate");
    Expect(NearlyEqual(virtualOnly.receiveBytesPerSecond, 1950.0),
           "virtual-only fallback should sum all valid connected adapters");
    Expect(NearlyEqual(virtualOnly.transmitBytesPerSecond, 195.0),
           "virtual-only fallback should sum transmit rates");
}

void TestLatestValue() {
    wm::LatestValue<int> buffer;
    for (int i = 1; i <= 100; ++i) {
        buffer.Write(i);
    }
    Expect(buffer.Read() == 100, "latest-value buffer should publish the last written value");
    Expect(buffer.Read() == 100, "latest-value buffer should keep the latest value for repeated reads");

    wm::LatestValue<std::uint64_t> threaded;
    constexpr std::uint64_t kLast = 20000;
    std::atomic<bool> writerDone{false};
    std::thread writer([&] {
        for (std::uint64_t i = 1; i <= kLast; ++i) {
            threaded.Write(i);
        }
        writerDone.store(true, std::memory_order_release);
    });

    std::uint64_t lastSeen = 0;
    bool monotonic = true;
    while (!writerDone.load(std::memory_order_acquire) || lastSeen < kLast) {
        const std::uint64_t value = threaded.Read();
        if (value < lastSeen || value > kLast) {
            monotonic = false;
            break;
        }
        lastSeen = value;
    }
    writer.join();

    Expect(monotonic, "latest-value reader should only observe monotonic published values");
    Expect(lastSeen == kLast, "latest-value reader should eventually observe the final value");
}

void TestGpuLuidParsing() {
    std::uint32_t high = 123;
    std::uint32_t low = 456;
    Expect(wm::ParseGpuLuid(
               L"pid_1234_luid_0x00000000_0x00010FDA_phys_0_eng_0_engtype_3D", high, low),
           "GPU engine instance LUID should parse");
    Expect(high == 0 && low == 0x00010FDA, "GPU engine LUID should preserve the low part");

    Expect(wm::ParseGpuLuid(L"luid_0x00000000_0x0001131f_phys_0", high, low),
           "GPU adapter memory instance LUID should parse");
    Expect(high == 0 && low == 0x0001131F, "GPU adapter memory LUID should parse lowercase hex");

    Expect(!wm::ParseGpuLuid(L"pid_1_no_luid_here", high, low),
           "instance without a LUID should be rejected");
    Expect(!wm::ParseGpuLuid(L"luid_0x1234", high, low),
           "truncated LUID should be rejected");
}

void TestGpuVersionFormatting() {
    Expect(wm::NvidiaShortDriverVersion(L"32.0.15.6094") == L"560.94",
           "NVIDIA Windows driver version should convert to the public short version");
    Expect(wm::NvidiaShortDriverVersion(L"32.0.15.7680") == L"576.80",
           "NVIDIA short version should retain the two-digit minor component");
    Expect(wm::NvidiaShortDriverVersion(L"32.0.16.1088") == L"610.88",
           "NVIDIA short version should handle the newer Windows version prefix");
    Expect(wm::NvidiaShortDriverVersion(L"27.21.14.5671") == L"456.71",
           "legacy NVIDIA Windows driver versions should also be recognized");
    Expect(wm::NvidiaShortDriverVersion(L"31.0.101.5187").empty(),
           "non-NVIDIA Windows driver versions should not be misread as NVIDIA versions");
    Expect(wm::NvidiaShortDriverVersion(L"32.0.15").empty(),
           "incomplete driver versions should be rejected");
    Expect(wm::NvidiaShortDriverVersion(L"32.0.15.6094.1").empty(),
           "driver versions with trailing components should be rejected");

    Expect(wm::FormatCudaDriverVersion(12060) == L"12.6",
           "NVML CUDA version 12060 should format as 12.6");
    Expect(wm::FormatCudaDriverVersion(12090) == L"12.9",
           "NVML CUDA version 12090 should format as 12.9");
    Expect(wm::FormatCudaDriverVersion(13000) == L"13.0",
           "NVML CUDA version 13000 should keep its .0 minor component");
    Expect(wm::FormatCudaDriverVersion(0).empty(),
           "an unavailable CUDA version should not format as 0.0");
    Expect(wm::FormatCudaDriverVersion(-1).empty(),
           "a negative CUDA version should be rejected");
}

#ifdef WM_HAVE_EMBEDDED_SENSORHOST
void TestEmbeddedTemperaturePayload() {
    std::error_code ec;
    const std::filesystem::path tempRoot = std::filesystem::temp_directory_path(ec);
    Expect(!ec, "temporary directory should be available");
    if (ec) {
        return;
    }
    const std::filesystem::path root =
        tempRoot / (L"WindowsMonitor-payload-test-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::remove_all(root, ec);
    ec.clear();

    std::wstring error;
    const std::wstring first = wm::EnsureTemperaturePayload(root.wstring(), &error);
    if (first.empty()) {
        std::fprintf(stderr, "payload extraction error: %s (root=%s)\n", Utf8(error).c_str(),
                     Utf8(root.wstring()).c_str());
    }
    Expect(!first.empty(), "embedded temperature payload should extract");
    Expect(error.empty(), "successful payload extraction should not set an error");
    if (!first.empty()) {
        const std::filesystem::path helper(first);
        const std::filesystem::path payloadDirectory = helper.parent_path();
        Expect(std::filesystem::exists(helper), "extracted helper executable should exist");
        const wchar_t* kPayloadFiles[] = {
            L"LibreHardwareMonitorLib.dll",
            L"HidSharp.dll",
            L"DiskInfoToolkit.dll",
            L"RAMSPDToolkit-NDD.dll",
            L"BlackSharp.Core.dll",
            L"System.Memory.dll",
            L"System.Buffers.dll",
            L"System.Numerics.Vectors.dll",
            L"System.Runtime.CompilerServices.Unsafe.dll",
            L"System.Security.AccessControl.dll",
            L"System.Security.Principal.Windows.dll",
            L"System.Threading.AccessControl.dll",
        };
        for (const wchar_t* name : kPayloadFiles) {
            if (!std::filesystem::exists(payloadDirectory / name)) {
                std::fprintf(stderr, "missing extracted payload file: %s\n", Utf8(name).c_str());
                Expect(false, "all embedded temperature payload files should exist");
            }
        }
        Expect(payloadDirectory.parent_path() == root,
               "payload should be extracted below the supplied runtime root");
        Expect(payloadDirectory.filename().wstring().size() == 64,
               "payload directory should be named by its SHA-256 digest");

        const std::uintmax_t helperSize = std::filesystem::file_size(helper, ec);
        Expect(!ec && helperSize > 0, "extracted helper should not be empty");

        std::wstring secondError;
        const std::wstring second = wm::EnsureTemperaturePayload(root.wstring(), &secondError);
        Expect(second == first && secondError.empty(),
               "a second call should reuse the verified payload");

        {
            std::ofstream corrupt(helper, std::ios::binary | std::ios::trunc);
            corrupt << "corrupt";
        }
        std::wstring thirdError;
        const std::wstring third = wm::EnsureTemperaturePayload(root.wstring(), &thirdError);
        Expect(third == first, "corrupted payload should be repaired at the same path");
        const std::uintmax_t repairedSize = std::filesystem::file_size(helper, ec);
        Expect(!ec && repairedSize == helperSize,
               "repaired helper should match the original payload size");
    }

    std::filesystem::remove_all(root, ec);
}
#endif

}  // namespace

int main() {
    TestCpuUsage();
    TestMemoryUsage();
    TestNetworkRate();
    TestAggregateNetworkRates();
    TestAggregateNetworkRatesPrefersHardware();
    TestLatestValue();
    TestGpuLuidParsing();
    TestGpuVersionFormatting();
#ifdef WM_HAVE_EMBEDDED_SENSORHOST
    TestEmbeddedTemperaturePayload();
#endif

    if (failures == 0) {
        std::puts("All core tests passed.");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
