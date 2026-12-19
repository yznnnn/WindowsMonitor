#!/usr/bin/env python3
"""Offline analysis for wm_calibrate JSONL output.

Examples
--------
    python analyze.py cpu    build-calib/cpu.jsonl
    python analyze.py memory build-calib/memory.jsonl
    python analyze.py gpu    build-calib/gpu.jsonl --nvml build-calib/nvml-gpu.jsonl
    python analyze.py net    build-calib/net.jsonl \
        --traffic build-calib/net-dl20.jsonl --traffic build-calib/net-dl80.jsonl ...

The output is Markdown so it can be pasted into the calibration report.

Sample attribution
------------------
wm_calibrate records a phase window [startQpc, endQpc] for every controlled
workload.  A sample's CPU/memory/network value describes the interval between
the previous sample and itself, so only samples whose *whole* interval lies
inside a phase are attributed to that phase (boundary samples are dropped).
This is what `phase_intervals()` implements.
"""

import argparse
import bisect
import json
import math
import statistics as stats
import sys

MIB = 1024.0 * 1024.0


def load_jsonl(path):
    with open(path, "r", encoding="utf-8") as handle:
        return [json.loads(line) for line in handle if line.strip()]


def mean(values):
    values = list(values)
    return sum(values) / len(values) if values else float("nan")


def stdev(values):
    values = list(values)
    return stats.stdev(values) if len(values) > 1 else 0.0


def split(rows):
    meta = next((r for r in rows if r.get("type") == "meta"), {})
    samples = [r for r in rows if r.get("type") == "sample"]
    phases = [r for r in rows if r.get("type") == "phase"]
    return meta, samples, phases


def phase_intervals(samples, phase):
    """[(previous, current)] pairs whose interval lies fully inside the phase."""
    result = []
    for i in range(1, len(samples)):
        previous = samples[i - 1]
        current = samples[i]
        if previous["qpc"] >= phase["startQpc"] and current["qpc"] <= phase["endQpc"]:
            result.append((previous, current))
    return result


def dt_seconds(previous, current, qpc_frequency):
    return (current["qpc"] - previous["qpc"]) / float(qpc_frequency)


def first_sample_after(samples, qpc):
    """First sample taken at/after `qpc` (for level measurements such as memory)."""
    for sample in samples:
        if sample["qpc"] >= qpc:
            return sample
    return None


def network_value(sample, key, hardware_only):
    total = 0.0
    for nic in sample.get("networks", []):
        if not nic.get("connected") or not nic.get("ratesValid"):
            continue
        if hardware_only and not nic.get("hardware"):
            continue
        total += nic.get(key, 0.0)
    return total


# ---------------------------------------------------------------------------
# CPU
# ---------------------------------------------------------------------------


def analyze_cpu(path):
    rows = load_jsonl(path)
    meta, samples, phases = split(rows)
    idle_phases = [p for p in phases if p.get("kind") == "idle"]
    idle_values = []
    for phase in idle_phases:
        idle_values.extend(
            cur["cpu"] for _, cur in phase_intervals(samples, phase) if cur.get("cpuValid")
        )
    baseline = mean(idle_values)

    lines = ["# CPU calibration", ""]
    lines.append(
        f"logical processors: {meta.get('logicalProcessors')} "
        f"(groups: {meta.get('processorGroups')}), CPU: {meta.get('cpuBrand')}"
    )
    for phase in idle_phases:
        vals = [
            cur["cpu"] for _, cur in phase_intervals(samples, phase) if cur.get("cpuValid")
        ]
        lines.append(
            f"- idle `{phase['name']}`: n={len(vals)}, mean={mean(vals):.3f}%"
        )
    lines.append(f"- baseline used below: **{baseline:.3f}%** (all idle phases)")
    lines.append("")
    lines.append(
        "| phase | n | monitor mean | expected increment | measured increment | error | relative |"
    )
    lines.append("|---|---:|---:|---:|---:|---:|---:|")

    errors = []
    for phase in phases:
        if phase.get("kind") != "cpu" or phase.get("sweep"):
            continue
        pairs = phase_intervals(samples, phase)
        vals = [cur["cpu"] for _, cur in pairs if cur.get("cpuValid")]
        if not vals:
            continue
        measured = mean(vals)
        increment = measured - baseline
        expected = phase.get("expectedIncrement", 0.0)
        error = increment - expected
        relative = error / expected * 100.0 if expected > 0 else float("nan")
        errors.append((phase["name"], error, expected))
        lines.append(
            f"| {phase['name']} | {len(vals)} | {measured:.3f} | {expected:.3f} | "
            f"{increment:.3f} | {error:+.3f} | {relative:+.1f}% |"
        )

    lines.append("")
    significant = [(name, err) for name, err, expected in errors if expected >= 3.0]
    if significant:
        lines.append(
            f"For levels with expected increment >= 3 pp: mean |error| = "
            f"{mean(abs(e) for _, e in significant):.3f} pp, max |error| = "
            f"{max(abs(e) for _, e in significant):.3f} pp."
        )

    sweeps = [p for p in phases if p.get("sweep")]
    if sweeps:
        correct = 0
        total = 0
        pinned = []
        other_means = []
        for phase in sweeps:
            core = phase["core"]
            for _, cur in phase_intervals(samples, phase):
                cores = cur.get("cores") or []
                if not cores:
                    continue
                total += 1
                if max(range(len(cores)), key=lambda i: cores[i]) == core:
                    correct += 1
                pinned.append(cores[core])
                other_means.append(mean(c for i, c in enumerate(cores) if i != core))
        expected_per_core = mean(sweeps[i].get("expectedCorePercent", 0.0) for i in range(len(sweeps)))
        lines.append("")
        lines.append(
            f"Per-core sweep: **{correct}/{total} samples had the pinned core as argmax** "
            f"across {len(sweeps)} pins; pinned core mean = {mean(pinned):.1f}%, "
            f"other cores mean = {mean(other_means):.1f}%, "
            f"thread-CPU-derived expected per-core mean = {expected_per_core:.1f}%."
        )
        lines.append(
            "Note: the per-core PDH counter reports total core utilisation (our load plus any "
            "background work on that core), so it may read higher than the load thread's own "
            "share."
        )

    return "\n".join(lines)


# ---------------------------------------------------------------------------
# Memory
# ---------------------------------------------------------------------------


def analyze_memory(path):
    rows = load_jsonl(path)
    meta, samples, phases = split(rows)
    lines = ["# Memory calibration", ""]
    lines.append(
        f"physical memory: {meta.get('totalPhysicalBytes', 0) / MIB:.1f} MiB, "
        f"available at start: {meta.get('availablePhysicalBytes', 0) / MIB:.1f} MiB"
    )
    lines.append("")
    idle_means = {
        phase["name"]: mean(cur["memUsed"] for _, cur in phase_intervals(samples, phase)) / MIB
        for phase in phases
        if phase["kind"] == "idle"
    }
    for name, value in idle_means.items():
        lines.append(f"- idle `{name}`: mean used {value:.1f} MiB")
    if len(idle_means) >= 2:
        values = list(idle_means.values())
        lines.append(
            f"- system-wide drift between first and last idle phase: "
            f"**{values[-1] - values[0]:+.1f} MiB** (background processes, not the monitor)"
        )
    lines.append("")
    lines.append(
        "| phase | n | allocated MiB | first-sample used step MiB | error MiB | "
        "hold-mean step MiB | commit step MiB |"
    )
    lines.append("|---|---:|---:|---:|---:|---:|---:|")

    previous_mean_used = None
    previous_mean_commit = None

    for phase in phases:
        pairs = phase_intervals(samples, phase)
        if phase["kind"] == "memory-alloc" and pairs:
            before_used = previous_mean_used
            before_commit = previous_mean_commit
            # Memory is a level, not an interval average: use the first sample
            # taken after the phase started (its interval may cross the phase
            # boundary, but the allocation was already in place).
            first = first_sample_after(samples, phase["startQpc"])
            allocated = phase["allocatedBytes"] / MIB
            step = (first["memUsed"] - before_used) / MIB
            error = step - allocated
            hold_mean = mean(cur["memUsed"] for _, cur in pairs) / MIB - before_used / MIB
            commit_step = (first["memCommitTotal"] - before_commit) / MIB
            lines.append(
                f"| {phase['name']} | {len(pairs)} | {allocated:.0f} | {step:.1f} | "
                f"{error:+.1f} | {hold_mean:.1f} | {commit_step:.1f} |"
            )
        elif phase["kind"] == "memory-freed" and pairs:
            before_used = previous_mean_used
            first = first_sample_after(samples, phase["startQpc"])
            drop = (before_used - first["memUsed"]) / MIB if first else float("nan")
            lines.append(
                f"| {phase['name']} (freed) | {len(pairs)} | - | {drop:.1f} | - | - | - |"
            )

        used = [cur["memUsed"] for _, cur in pairs]
        commits = [cur["memCommitTotal"] for _, cur in pairs]
        if used:
            previous_mean_used = mean(used)
            previous_mean_commit = mean(commits)

    lines.append("")
    lines.append(
        "`first-sample used step` is the first sample taken at/after the phase start minus "
        "the hold-phase mean of the preceding phase. Memory is a level, not an interval "
        "average: that sample may still cover part of the boundary, but the allocation was "
        "already in place. `hold-mean step` is noisier because system-wide used memory "
        "drifts during the hold (see the idle means above); the freed rows are the drop for "
        "the first sample after the release and include the same background drift."
    )
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# GPU
# ---------------------------------------------------------------------------


def find_gpu_index(samples, substring):
    lowered = substring.lower()
    for sample in samples:
        for i, gpu in enumerate(sample.get("gpus", [])):
            if lowered in gpu.get("name", "").lower():
                return i
    return None


def analyze_gpu(path, nvml_path=None):
    rows = load_jsonl(path)
    meta, samples, phases = split(rows)
    gpu_index = find_gpu_index(samples, "NVIDIA")
    if gpu_index is None:
        gpu_index = 0
    if not samples or not samples[-1].get("gpus"):
        return "# GPU calibration\n\nno GPU samples\n"
    gpu = samples[-1]["gpus"][gpu_index]

    lines = ["# GPU calibration", ""]
    lines.append(
        f"adapter: {gpu.get('name')} (luid {gpu.get('luidHigh')}:{gpu.get('luidLow')}, "
        f"dedicated total {gpu.get('total', 0) / MIB:.0f} MiB)"
    )
    lines.append("")

    nvml = []
    if nvml_path:
        nvml = [r for r in load_jsonl(nvml_path) if "gpu" in r]

    lines.append(
        "| phase | n | monitor util % | NVML util % | dedicated MiB | NVML used MiB | temp C |"
    )
    lines.append("|---|---:|---:|---:|---:|---:|---:|")
    idle_util = None
    idle_dedicated = None
    previous_dedicated = None
    for phase in phases:
        pairs = phase_intervals(samples, phase)
        if not pairs:
            continue
        gpu_values = [cur["gpus"][gpu_index] for _, cur in pairs if len(cur.get("gpus", [])) > gpu_index]
        if not gpu_values:
            continue
        util = mean(g["util"] for g in gpu_values if g.get("utilValid"))
        dedicated = mean(g["dedicated"] for g in gpu_values) / MIB
        nv = [r for r in nvml if phase["startQpc"] <= r["qpc"] <= phase["endQpc"]]
        nv_util = mean(r["gpu"][0].get("util", 0) for r in nv) if nv else float("nan")
        nv_mem = mean(r["gpu"][0].get("memUsed", 0) for r in nv) / MIB if nv else float("nan")
        nv_temp = mean(r["gpu"][0].get("temp", 0) for r in nv) if nv else float("nan")
        lines.append(
            f"| {phase['name']} | {len(gpu_values)} | {util:.1f} | {nv_util:.1f} | "
            f"{dedicated:.1f} | {nv_mem:.1f} | {nv_temp:.1f} |"
        )
        if phase["kind"] == "idle" and idle_util is None:
            idle_util = util
            idle_dedicated = dedicated
        if phase["kind"] == "gpu-vram":
            expected = phase.get("bytes", 0) / MIB
            step = dedicated - previous_dedicated
            lines.append("")
            lines.append(
                f"VRAM step for {phase['name']}: measured **{step:+.1f} MiB**, expected "
                f"**{expected:.0f} MiB** (dedicated usage before allocation "
                f"{previous_dedicated:.1f} MiB)."
            )
            lines.append("")
        if phase["kind"] in ("idle", "gpu-load", "gpu-vram"):
            previous_dedicated = dedicated

    return "\n".join(lines)


# ---------------------------------------------------------------------------
# Network
# ---------------------------------------------------------------------------


def traffic_rate_function(traffic_rows):
    buckets = [r for r in traffic_rows if r.get("type") == "bucket"]
    end = next((r for r in traffic_rows if r.get("type") == "end"), buckets[-1] if buckets else None)
    if not buckets:
        raise ValueError("traffic file has no bucket records")
    times = [b["qpc"] for b in buckets]
    cumulative = [b["bytes"] for b in buckets]

    def cum_at(qpc):
        if qpc <= times[0]:
            return 0.0
        if qpc >= times[-1]:
            return float(cumulative[-1])
        i = bisect.bisect_right(times, qpc) - 1
        if i >= len(times) - 1:
            return float(cumulative[-1])
        span = times[i + 1] - times[i]
        if span <= 0:
            return float(cumulative[i])
        return cumulative[i] + (qpc - times[i]) / span * (cumulative[i + 1] - cumulative[i])

    return buckets[0]["qpc"], end["qpc"], cum_at, end


def analyze_net(path, traffic_paths):
    rows = load_jsonl(path)
    meta, samples, phases = split(rows)
    lines = ["# Network calibration", ""]
    lines.append(f"monitor samples: {len(samples)}")
    lines.append("")
    lines.append(
        "| traffic | n | generator payload | monitor | ratio | per-sample ratio min..max | "
        "old all-adapter sum |"
    )
    lines.append("|---|---:|---:|---:|---:|---|---:|")

    for traffic_path in traffic_paths:
        traffic = load_jsonl(traffic_path)
        tmeta = next((r for r in traffic if r.get("type") == "meta"), {})
        if not tmeta:
            continue
        start_qpc, end_qpc, cum_at, end = traffic_rate_function(traffic)
        mode = tmeta.get("mode", "download")
        up = mode == "upload"
        key = "tx" if up else "rx"

        gen_values = []
        mon_values = []
        mon_all_values = []
        total_mon = 0.0
        total_gen = 0.0
        total_all = 0.0
        total_time = 0.0
        ratios = []
        for i in range(1, len(samples)):
            previous = samples[i - 1]
            current = samples[i]
            if previous["qpc"] < start_qpc or current["qpc"] > end_qpc:
                continue
            dt = dt_seconds(previous, current, meta.get("qpcFrequency", 1))
            if dt <= 0:
                continue
            gen = (cum_at(current["qpc"]) - cum_at(previous["qpc"])) / dt
            mon = network_value(current, key, hardware_only=True)
            all_adapters = network_value(current, key, hardware_only=False)
            gen_values.append(gen)
            mon_values.append(mon)
            mon_all_values.append(all_adapters)
            total_mon += mon * dt
            total_all += all_adapters * dt
            total_gen += gen * dt
            total_time += dt
            if gen > 0:
                ratios.append(mon / gen)

        if not gen_values:
            lines.append(f"| {traffic_path} | 0 | - | - | - | - | - |")
            continue
        gen_rate = total_gen / total_time
        mon_rate = total_mon / total_time
        label = f"{mode} {tmeta.get('rateMbps')} Mbps"
        ratio_text = f"{mon_rate / gen_rate:.3f}" if gen_rate > 0 else "n/a"
        lines.append(
            f"| {label} | {len(gen_values)} | {gen_rate * 8 / 1e6:.2f} Mbps | "
            f"{mon_rate * 8 / 1e6:.2f} Mbps | {ratio_text} | "
            f"{min(ratios):.3f}..{max(ratios):.3f} | {total_all / total_time * 8 / 1e6:.2f} Mbps |"
        )

    lines.append("")
    lines.append(
        "`monitor` is the sum over connected, rate-valid *hardware* adapters (the "
        "taskbar aggregate rule after this change). `old all-adapter sum` is the previous "
        "rule that also added VPN/virtual adapters."
    )
    return "\n".join(lines)


# ---------------------------------------------------------------------------


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("cpu")
    p.add_argument("file")
    p = sub.add_parser("memory")
    p.add_argument("file")
    p = sub.add_parser("gpu")
    p.add_argument("file")
    p.add_argument("--nvml")
    p = sub.add_parser("net")
    p.add_argument("file")
    p.add_argument("--traffic", action="append", default=[])
    args = parser.parse_args(argv)

    if args.command == "cpu":
        print(analyze_cpu(args.file))
    elif args.command == "memory":
        print(analyze_memory(args.file))
    elif args.command == "gpu":
        print(analyze_gpu(args.file, args.nvml))
    elif args.command == "net":
        print(analyze_net(args.file, args.traffic))
    return 0


if __name__ == "__main__":
    sys.exit(main())
