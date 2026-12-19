#include "core/metrics.h"
#include "core/latest_value.h"
#include "core/details.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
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

}  // namespace

int main() {
    TestCpuUsage();
    TestMemoryUsage();
    TestLatestValue();
    TestGpuLuidParsing();

    if (failures == 0) {
        std::puts("All core tests passed.");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
