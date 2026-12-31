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

Upstream SHA-256 digests of the exact vendored binaries above (verify before any future
version bump):

| File | SHA-256 |
|---|---|
| `BlackSharp.Core.dll` | `cafb93afcc8d8a367e21f619673d05c06887d8964867fed1371f02ded1cd3e23` |
| `DiskInfoToolkit.dll` | `1acbf51b3c10c51c986cf43021680d34a2e38d9a5ba652bcfa9a1b5f7fc09800` |
| `HidSharp.dll` | `d86690efde30ea9179f669320f39148853793b743a98b531afeaf30598e22f54` |
| `LibreHardwareMonitorLib.dll` | `6ebc194316536ba61af5be24508ad9fcbb2ecc685e716c12e787c79530f66bf0` |
| `RAMSPDToolkit-NDD.dll` | `b6882354c7c8ec186617e421507743dbfae09c5c1fc24cef76a1d0c0c26651de` |
| `System.Buffers.dll` | `2d78d770c9cb997199154ae8c018b9f1d1efbc86729f7264dde6dbad2a12cac3` |
| `System.Memory.dll` | `d5e8e4866f9cfa66f7765660f84b210198893e55335487afe5ebda342c0e913d` |
| `System.Numerics.Vectors.dll` | `20c2fa81b8c70d651099d762954f285fd4f942e63b2d7217c145dab8d4b2f4c9` |
| `System.Runtime.CompilerServices.Unsafe.dll` | `08cbd7278b66f1e68425a82d4b97181a4130d93e3dd91831407aba7212ccdacf` |
| `System.Security.AccessControl.dll` | `ff14c5f628b9a6798d173aefbba0a43d61e66f715108e2576ac0d3dfab9071d0` |
| `System.Security.Principal.Windows.dll` | `b4d8e15adc235d0e858e39b5133e5d00a4baa8c94f4f39e3b5e791b0f9c0c806` |
| `System.Threading.AccessControl.dll` | `5e3a3902f04f840c0fc1f9c2f249f804f6cfdf7901b2e06778bc2a4603ae4694` |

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
