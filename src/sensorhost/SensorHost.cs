using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Pipes;
using System.Security.Principal;
using System.Text;
using System.Threading;
using LibreHardwareMonitor.Hardware;

namespace WindowsMonitor.SensorHost
{
    internal static class Program
    {
        private static string Clean(string value)
        {
            if (value == null)
            {
                return string.Empty;
            }
            return value.Replace('\t', ' ').Replace('\r', ' ').Replace('\n', ' ');
        }

        private static bool IsElevated()
        {
            using (WindowsIdentity identity = WindowsIdentity.GetCurrent())
            {
                return new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator);
            }
        }

        private static ISensor PickTemperature(IHardware hardware, string preferred, string fallback)
        {
            ISensor first = null;
            foreach (ISensor sensor in hardware.Sensors)
            {
                if (sensor.SensorType != SensorType.Temperature || !sensor.Value.HasValue)
                {
                    continue;
                }
                if (first == null)
                {
                    first = sensor;
                }
                if (string.Equals(sensor.Name, preferred, StringComparison.OrdinalIgnoreCase))
                {
                    return sensor;
                }
            }
            if (fallback != null)
            {
                foreach (ISensor sensor in hardware.Sensors)
                {
                    if (sensor.SensorType == SensorType.Temperature && sensor.Value.HasValue &&
                        sensor.Name.IndexOf(fallback, StringComparison.OrdinalIgnoreCase) >= 0)
                    {
                        return sensor;
                    }
                }
            }
            return first;
        }

        private static bool EmitTemperature(StreamWriter writer, string category, IHardware hardware,
                                            ISensor sensor)
        {
            if (sensor == null || !sensor.Value.HasValue)
            {
                return false;
            }
            writer.WriteLine("temp\t" + category + "\t" + Clean(hardware.Name) + "\t" +
                             Clean(sensor.Name) + "\t" +
                             sensor.Value.Value.ToString("0.##", CultureInfo.InvariantCulture));
            return true;
        }

        private static bool IsPawnIoInstalled()
        {
            // LibreHardwareMonitorLib 0.9.6 reads Intel/AMD CPU temperature
            // through the signed PawnIO driver; without it no CPU sensor is
            // exposed and the user needs to install PawnIO 2.2.0.
            try
            {
                string drivers = Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.System), "drivers");
                return File.Exists(Path.Combine(drivers, "PawnIO.sys"));
            }
            catch
            {
                return false;
            }
        }

        private static string NoSensorStatus(bool elevated)
        {
            if (!IsPawnIoInstalled())
            {
                return "未读取到温度传感器：CPU 温度需安装 PawnIO 2.2.0 驱动";
            }
            if (!elevated)
            {
                return "未读取到温度传感器：需要以管理员权限运行";
            }
            return "未读取到温度传感器";
        }

        private static int Main(string[] args)
        {
            if (args.Length < 1)
            {
                return 2;
            }

            NamedPipeClientStream pipe = null;
            int exitCode = 0;
            try
            {
                pipe = new NamedPipeClientStream(".", args[0], PipeDirection.Out);
                pipe.Connect(15000);

                using (StreamWriter writer = new StreamWriter(pipe, new UTF8Encoding(false)))
                {
                    writer.AutoFlush = true;
                    writer.NewLine = "\n";
                    writer.WriteLine("status\tstarting");

                    Computer computer = new Computer();
                    computer.IsCpuEnabled = true;
                    computer.IsGpuEnabled = true;
                    computer.IsMotherboardEnabled = false;
                    computer.IsMemoryEnabled = false;
                    computer.IsStorageEnabled = false;
                    computer.IsNetworkEnabled = false;
                    computer.IsControllerEnabled = false;
                    computer.IsPsuEnabled = false;
                    computer.IsBatteryEnabled = false;

                    try
                    {
                        computer.Open();
                        bool elevated = IsElevated();
                        Stopwatch cycleTimer = Stopwatch.StartNew();
                        while (true)
                        {
                            cycleTimer.Restart();
                            writer.WriteLine("begin");
                            writer.WriteLine("info\televated\t" + (elevated ? "1" : "0"));
                            bool anyTemperature = false;

                            foreach (IHardware hardware in computer.Hardware)
                            {
                                try
                                {
                                    hardware.Update();
                                }
                                catch
                                {
                                    // A single unavailable device must not stop the other readings.
                                }
                                foreach (IHardware subHardware in hardware.SubHardware)
                                {
                                    try
                                    {
                                        subHardware.Update();
                                    }
                                    catch
                                    {
                                    }
                                }

                                if (hardware.HardwareType == HardwareType.Cpu)
                                {
                                    ISensor sensor = PickTemperature(hardware, "CPU Package",
                                                                     "Core Average");
                                    if (sensor == null)
                                    {
                                        sensor = PickTemperature(hardware, "Core Max", null);
                                    }
                                    anyTemperature |= EmitTemperature(writer, "cpu", hardware, sensor);
                                }
                                else if (hardware.HardwareType == HardwareType.GpuNvidia ||
                                         hardware.HardwareType == HardwareType.GpuAmd ||
                                         hardware.HardwareType == HardwareType.GpuIntel)
                                {
                                    ISensor sensor = PickTemperature(hardware, "GPU Core",
                                                                     "GPU Hot Spot");
                                    anyTemperature |= EmitTemperature(writer, "gpu", hardware, sensor);
                                }
                            }

                            if (!anyTemperature)
                            {
                                writer.WriteLine("status\t" + Clean(NoSensorStatus(elevated)));
                            }
                            writer.WriteLine("end");
                            long elapsedMs = cycleTimer.ElapsedMilliseconds;
                            int sleepMs = (int)Math.Max(100L, 1000L - elapsedMs);
                            Thread.Sleep(sleepMs);
                        }
                    }
                    catch (Exception exception)
                    {
                        writer.WriteLine("error\t" + Clean(exception.GetType().Name + ": " +
                                                           exception.Message));
                        exitCode = 1;
                    }
                    finally
                    {
                        computer.Close();
                    }
                }
            }
            catch (Exception exception)
            {
                // Report connect timeout (exit 3) separately from other failures (exit 2).
                exitCode = exception is TimeoutException ? 3 : 2;
                try
                {
                    if (pipe != null && pipe.IsConnected)
                    {
                        using (StreamWriter errorWriter = new StreamWriter(
                                   pipe, new UTF8Encoding(false), 1024, true))
                        {
                            errorWriter.AutoFlush = true;
                            errorWriter.NewLine = "\n";
                            errorWriter.WriteLine("error\t" + Clean(
                                exception.GetType().Name + ": " + exception.Message));
                        }
                    }
                }
                catch
                {
                    // Pipe write failed (parent exited); exit code still reports failure.
                }
            }
            finally
            {
                if (pipe != null)
                {
                    pipe.Dispose();
                }
            }
            return exitCode;
        }
    }
}
