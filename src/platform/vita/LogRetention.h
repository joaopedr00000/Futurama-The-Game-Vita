#pragma once
#include <string_view>

namespace fut::vita_logs {
inline constexpr unsigned build = 56;
// Only names emitted by this port, not arbitrary *.log or *.csv.
constexpr bool Obsolete(std::string_view name, unsigned current = build) {
    if (name == "boot.log" || name == "lab_boot.log" ||
        name == "lab_decisions.log" || name == "lab_pickups.log" ||
        name == "lab_trace.csv" || name == "perf.csv") return true;
    constexpr std::string_view prefixes[] = {
        "boot_", "prompts_", "lab_boot_", "lab_decisions_", "lab_pickups_", "lab_trace_", "perf_"
    };
    for (auto prefix : prefixes) {
        const auto suffix = (prefix == "lab_trace_" || prefix == "perf_") ? ".csv" : ".log";
        if (!name.starts_with(prefix) || !name.ends_with(suffix) ||
            name.size() != prefix.size() + 4 + 4) continue;
        unsigned version = 0;
        for (char c : name.substr(prefix.size(),4)) {
            if (c < '0' || c > '9') return false;
            version = version * 10 + unsigned(c - '0');
        }
        // Keep the previous hardware capture available for A/B comparison.
        return version < current && version<40;
    }
    return false;
}
static_assert(Obsolete("boot.log"));
static_assert(Obsolete("perf_0023.csv"));
static_assert(Obsolete("lab_boot_0019.log"));
static_assert(Obsolete("lab_pickups_0001.log"));
static_assert(Obsolete("perf_0024.csv"));
static_assert(Obsolete("boot_0025.log"));
static_assert(Obsolete("perf_0025.csv"));
static_assert(Obsolete("perf_0026.csv"));
static_assert(Obsolete("perf_0027.csv"));
static_assert(Obsolete("perf_0028.csv"));
static_assert(Obsolete("perf_0029.csv"));
static_assert(Obsolete("perf_0030.csv"));
static_assert(Obsolete("perf_0031.csv"));
static_assert(Obsolete("perf_0032.csv"));
static_assert(Obsolete("perf_0033.csv"));
static_assert(Obsolete("perf_0034.csv"));
static_assert(Obsolete("perf_0035.csv"));
static_assert(Obsolete("perf_0036.csv"));
static_assert(Obsolete("perf_0037.csv"));
static_assert(Obsolete("perf_0038.csv"));
static_assert(Obsolete("perf_0039.csv"));
static_assert(!Obsolete("perf_0040.csv"));
static_assert(!Obsolete("perf_0041.csv"));
static_assert(!Obsolete("perf_0042.csv"));
static_assert(!Obsolete("perf_0043.csv"));
static_assert(!Obsolete("lab_boot_0043.log"));
static_assert(!Obsolete("perf_0044.csv"));
static_assert(!Obsolete("lab_decisions_0044.log"));
static_assert(!Obsolete("perf_0045.csv"));
static_assert(!Obsolete("lab_boot_0046.log"));
static_assert(!Obsolete("lab_boot_0048.log"));
static_assert(!Obsolete("lab_boot_0049.log"));
static_assert(!Obsolete("lab_boot_0050.log"));
static_assert(!Obsolete("benchmark_0033_summary.csv"));
static_assert(!Obsolete("benchmark_0032_Level1-3_baseline_idle.csv"));
static_assert(!Obsolete("route_Level1-3.bin"));
static_assert(!Obsolete("perf_0023.log"));
static_assert(!Obsolete("perf_0023-1.csv"));
static_assert(!Obsolete("game.iso"));
static_assert(!Obsolete("saves"));
static_assert(!Obsolete("keep_logs"));
static_assert(!Obsolete("../perf_0023.csv"));
static_assert(!Obsolete("custom.log"));
}
