# LibreHardwareMonitorLib + HidSharp

These files are vendored for the optional `WindowsMonitor.SensorHost.exe` helper:

| File | Package | Version | License |
|---|---|---|---|
| `LibreHardwareMonitorLib.dll` | LibreHardwareMonitorLib (`lib/net472`) | 0.9.4 | MPL-2.0 |
| `HidSharp.dll` | HidSharp (`lib/net35`) | 2.1.0 | Apache-2.0 |

- LibreHardwareMonitor: <https://github.com/LibreHardwareMonitor/LibreHardwareMonitor>
- LibreHardwareMonitorLib on NuGet: <https://www.nuget.org/packages/LibreHardwareMonitorLib/0.9.4>
- HidSharp: <https://www.nuget.org/packages/HidSharp/2.1.0>
- HidSharp license: <https://www.zer7.com/files/oss/hidsharp/LICENSE.txt>

The license texts are included next to the DLLs. The helper is built with the
.NET Framework 4.x `csc.exe`; the main application does not load these
assemblies and does not require .NET.

LibreHardwareMonitor may install its own low-level driver when elevated and
enabled. It runs only inside the optional helper process, never in the main
WindowsMonitor process.
