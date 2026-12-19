#!/usr/bin/env python3
"""Sample NVIDIA GPU metrics through NVML for cross-checking wm_calibrate.

Run it next to `wm_calibrate gpu` and pass the output to
`analyze.py gpu ... --nvml FILE`.

    python nvml_sampler.py --out nvml-gpu.jsonl --seconds 90

Each record contains the raw QueryPerformanceCounter value, the same clock
wm_calibrate records, so the analysis aligns by QPC rather than wall time.
Only the Python standard library and nvml.dll (shipped with the NVIDIA driver)
are required.
"""

import argparse
import ctypes
import json
import time

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
_qpc = ctypes.c_longlong()
_freq = ctypes.c_longlong()
kernel32.QueryPerformanceCounter(ctypes.byref(_qpc))
kernel32.QueryPerformanceFrequency(ctypes.byref(_freq))
QPC_FREQUENCY = _freq.value or 1


def qpc_now():
    kernel32.QueryPerformanceCounter(ctypes.byref(_qpc))
    return _qpc.value


class NvmlUtilization(ctypes.Structure):
    _fields_ = [("gpu", ctypes.c_uint), ("memory", ctypes.c_uint)]


class NvmlMemory(ctypes.Structure):
    _fields_ = [
        ("total", ctypes.c_ulonglong),
        ("free", ctypes.c_ulonglong),
        ("used", ctypes.c_ulonglong),
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True)
    parser.add_argument("--seconds", type=float, default=90.0)
    parser.add_argument("--interval", type=float, default=0.25)
    args = parser.parse_args()

    nvml = ctypes.WinDLL("nvml.dll")
    if nvml.nvmlInit_v2() != 0:
        raise SystemExit("nvmlInit_v2 failed")

    try:
        count = ctypes.c_uint()
        if nvml.nvmlDeviceGetCount_v2(ctypes.byref(count)) != 0:
            raise SystemExit("nvmlDeviceGetCount_v2 failed")
        handles = []
        names = []
        for index in range(count.value):
            handle = ctypes.c_void_p()
            if nvml.nvmlDeviceGetHandleByIndex_v2(index, ctypes.byref(handle)) != 0:
                raise SystemExit(f"nvmlDeviceGetHandleByIndex_v2({index}) failed")
            handles.append(handle)
            name = ctypes.create_string_buffer(96)
            nvml.nvmlDeviceGetName(handle, name, 96)
            names.append(name.value.decode("utf-8", "replace"))

        start = qpc_now()
        deadline = start + int(args.seconds * QPC_FREQUENCY)
        with open(args.out, "w", encoding="utf-8") as output:
            output.write(json.dumps({
                "type": "meta", "tool": "nvml_sampler", "qpcFrequency": QPC_FREQUENCY,
                "names": names, "wallClockUnixMs": int(time.time() * 1000),
            }) + "\n")
            while qpc_now() < deadline:
                record = {"qpc": qpc_now(), "gpu": []}
                for index, handle in enumerate(handles):
                    util = NvmlUtilization()
                    memory = NvmlMemory()
                    temperature = ctypes.c_uint()
                    rc_util = nvml.nvmlDeviceGetUtilizationRates(handle, ctypes.byref(util))
                    rc_mem = nvml.nvmlDeviceGetMemoryInfo(handle, ctypes.byref(memory))
                    rc_temp = nvml.nvmlDeviceGetTemperature(handle, 0, ctypes.byref(temperature))
                    record["gpu"].append({
                        "index": index,
                        "name": names[index],
                        "util": util.gpu if rc_util == 0 else None,
                        "memUtil": util.memory if rc_util == 0 else None,
                        "memUsed": memory.used if rc_mem == 0 else None,
                        "temp": temperature.value if rc_temp == 0 else None,
                    })
                output.write(json.dumps(record) + "\n")
                output.flush()
                time.sleep(args.interval)
    finally:
        nvml.nvmlShutdown()


if __name__ == "__main__":
    main()
