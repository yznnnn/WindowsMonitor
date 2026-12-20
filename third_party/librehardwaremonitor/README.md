# LibreHardwareMonitorLib 0.9.6 and dependencies

These vendored DLLs are embedded in `WindowsMonitor.exe` and used only by the
optional `WindowsMonitor.SensorHost.exe` helper. They come from the official
LibreHardwareMonitor v0.9.6 release (`LibreHardwareMonitor.zip`, net472/win-x64)
and are unmodified.

| File | Package | Version | License |
|---|---|---|---|
| `LibreHardwareMonitorLib.dll` | LibreHardwareMonitorLib | 0.9.6 | MPL-2.0 |
| `DiskInfoToolkit.dll` | DiskInfoToolkit | 1.1.2 | MPL-2.0 |
| `RAMSPDToolkit-NDD.dll` | RAMSPDToolkit-NDD | 1.4.2 | MPL-2.0 |
| `BlackSharp.Core.dll` | BlackSharp.Core | 1.0.7 | MPL-2.0 |
| `HidSharp.dll` | HidSharp | 2.6.4 | Apache-2.0 |
| `System.Memory.dll` | System.Memory | 4.6.3 | MIT |
| `System.Buffers.dll` | System.Buffers | 4.6.1 | MIT |
| `System.Numerics.Vectors.dll` | System.Numerics.Vectors | 4.6.1 | MIT |
| `System.Runtime.CompilerServices.Unsafe.dll` | System.Runtime.CompilerServices.Unsafe | 6.1.2 | MIT |
| `System.Security.AccessControl.dll` | System.Security.AccessControl | 6.0.0 | MIT |
| `System.Security.Principal.Windows.dll` | System.Security.Principal.Windows | 5.0.0 | MIT |
| `System.Threading.AccessControl.dll` | System.Threading.AccessControl | 10.0.3 | MIT |

License texts are in this directory:

- `LICENSE-LibreHardwareMonitor.txt` — MPL-2.0 (also used by DiskInfoToolkit,
  RAMSPDToolkit-NDD and BlackSharp.Core)
- `LICENSE-HidSharp.txt` — Apache-2.0
- `LICENSE-Microsoft-MIT.txt` — MIT (Microsoft/.NET Foundation runtime assemblies)

Sources:

- LibreHardwareMonitor v0.9.6:
  <https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/releases/tag/v0.9.6>
- DiskInfoToolkit: <https://github.com/Blacktempel/DiskInfoToolkit>
- RAMSPDToolkit: <https://github.com/Blacktempel/RAMSPDToolkit>
- HidSharp: <https://software.seekye.com/hidsharp>
- Microsoft runtime packages are published by the .NET Foundation on NuGet.

The helper is built with the .NET Framework 4.8 `csc.exe`; the main application
does not load these assemblies and does not require .NET.

LibreHardwareMonitorLib 0.9.6 replaced WinRing0 with PawnIO. **PawnIO 2.2.0 is
not bundled here**: CPU temperature needs a separate one-time install of the
official signed PawnIO driver from
<https://github.com/namazso/PawnIO.Setup/releases> (or <https://pawnio.eu/>).
GPU temperature works without PawnIO. Do not re-add the old 0.9.4
LibreHardwareMonitorLib or the WinRing0 driver; Windows Defender flags it as
`VulnerableDriver:WinNT/Winring0`.
