using System;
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

        private static void EmitTemperature(StreamWriter writer, string category, IHardware hardware,
                                            ISensor sensor)
        {
            if (sensor == null || !sensor.Value.HasValue)
            {
                return;
            }
            writer.WriteLine("temp\t" + category + "\t" + Clean(hardware.Name) + "\t" +
                             Clean(sensor.Name) + "\t" +
                             sensor.Value.Value.ToString("0.##", CultureInfo.InvariantCulture));
        }

        private static void Main(string[] args)
        {
            if (args.Length < 1)
            {
                return;
            }

            NamedPipeClientStream pipe = null;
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
                        while (true)
                        {
                            writer.WriteLine("begin");
                            writer.WriteLine("info\televated\t" + (elevated ? "1" : "0"));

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
                                    EmitTemperature(writer, "cpu", hardware, sensor);
                                }
                                else if (hardware.HardwareType == HardwareType.GpuNvidia ||
                                         hardware.HardwareType == HardwareType.GpuAmd ||
                                         hardware.HardwareType == HardwareType.GpuIntel)
                                {
                                    ISensor sensor = PickTemperature(hardware, "GPU Core",
                                                                     "GPU Hot Spot");
                                    EmitTemperature(writer, "gpu", hardware, sensor);
                                }
                            }

                            writer.WriteLine("end");
                            Thread.Sleep(1000);
                        }
                    }
                    catch (Exception exception)
                    {
                        writer.WriteLine("error\t" + Clean(exception.GetType().Name + ": " +
                                                           exception.Message));
                    }
                    finally
                    {
                        computer.Close();
                    }
                }
            }
            catch (Exception exception)
            {
                // The parent may have exited; there is nowhere useful to report this.
                string ignored = exception.Message;
            }
            finally
            {
                if (pipe != null)
                {
                    pipe.Dispose();
                }
            }
        }
    }
}
