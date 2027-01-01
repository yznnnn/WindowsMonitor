using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net.NetworkInformation;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using Microsoft.Win32;

namespace WmSoak
{
    static class Native
    {
        public delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);

        [StructLayout(LayoutKind.Sequential)]
        public struct RECT { public int Left, Top, Right, Bottom; }
        [StructLayout(LayoutKind.Sequential)]
        public struct POINT { public int X, Y; }
        [StructLayout(LayoutKind.Sequential)]
        public struct FILETIME { public uint LowDateTime, HighDateTime; }
        [StructLayout(LayoutKind.Sequential)]
        public struct MEMORYSTATUSEX
        {
            public uint dwLength;
            public uint dwMemoryLoad;
            public ulong ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile;
            public ulong ullTotalVirtual, ullAvailVirtual, ullAvailExtendedVirtual;
        }

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        public static extern IntPtr FindWindow(string cls, string title);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, string title);
        [DllImport("user32.dll")]
        public static extern bool EnumChildWindows(IntPtr parent, EnumProc cb, IntPtr lParam);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        public static extern int GetClassName(IntPtr hwnd, StringBuilder sb, int max);
        [DllImport("user32.dll")]
        public static extern bool IsWindowVisible(IntPtr hwnd);
        [DllImport("user32.dll")]
        public static extern bool IsWindow(IntPtr hwnd);
        [DllImport("user32.dll")]
        public static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
        [DllImport("user32.dll")]
        public static extern bool GetClientRect(IntPtr hwnd, out RECT rect);
        [DllImport("user32.dll")]
        public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        public static extern bool PostMessage(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        public static extern IntPtr SendMessageTimeout(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam, uint flags, uint timeout, out IntPtr result);
        [DllImport("user32.dll")]
        public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdc, uint flags);
        [DllImport("user32.dll")]
        public static extern uint GetGuiResources(IntPtr process, uint flags);
        [DllImport("user32.dll")]
        public static extern bool SetProcessDPIAware();
        [DllImport("user32.dll")]
        public static extern bool SetCursorPos(int x, int y);
        [DllImport("user32.dll")]
        public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
        [DllImport("user32.dll")]
        public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
        [DllImport("user32.dll")]
        public static extern uint GetDpiForWindow(IntPtr hwnd);
        [DllImport("kernel32.dll")]
        public static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
        [DllImport("kernel32.dll")]
        public static extern bool CloseHandle(IntPtr handle);
        [DllImport("kernel32.dll")]
        public static extern bool GetSystemTimes(out FILETIME idle, out FILETIME kernel, out FILETIME user);
        [DllImport("kernel32.dll")]
        public static extern bool GlobalMemoryStatusEx(ref MEMORYSTATUSEX mem);
        [DllImport("user32.dll")]
        public static extern uint GetLastError();
        [DllImport("user32.dll")]
        public static extern IntPtr GetForegroundWindow();

        public static IntPtr LParam(int x, int y)
        {
            return (IntPtr)((y << 16) | (x & 0xFFFF));
        }

        public static string WindowClass(IntPtr hwnd)
        {
            StringBuilder sb = new StringBuilder(128);
            GetClassName(hwnd, sb, sb.Capacity);
            return sb.ToString();
        }
    }

    class CpuLoad
    {
        private volatile int targetPercent;
        private volatile bool stopping;
        private List<Thread> threads = new List<Thread>();
        private int workerCount;

        public void Start()
        {
            workerCount = Environment.ProcessorCount;
            for (int i = 0; i < workerCount; i++)
            {
                int index = i;
                Thread t = new Thread(delegate() { Worker(index); });
                t.IsBackground = true;
                t.Priority = ThreadPriority.Normal;
                t.Start();
                threads.Add(t);
            }
        }

        public void SetTarget(int percent)
        {
            if (percent < 0) percent = 0;
            if (percent > 100) percent = 100;
            targetPercent = percent;
        }

        public int Target { get { return targetPercent; } }

        public void Stop()
        {
            stopping = true;
            targetPercent = 0;
            foreach (Thread t in threads)
            {
                try { t.Join(1000); } catch { }
            }
            threads.Clear();
        }

        private void Worker(int index)
        {
            Stopwatch sw = Stopwatch.StartNew();
            while (!stopping)
            {
                int target = targetPercent;
                int cores = workerCount > 0 ? workerCount : Environment.ProcessorCount;
                int full = (target * cores) / 100;
                int frac = (target * cores) % 100;
                if (index < full)
                {
                    while (!stopping && targetPercent > 0)
                    {
                        Thread.SpinWait(1000);
                        if (sw.ElapsedMilliseconds > 1000) { sw.Restart(); target = targetPercent; if (target <= 0) break; full = (target * cores) / 100; if (index >= full) break; }
                    }
                    continue;
                }
                if (index == full && frac > 0)
                {
                    long period = Stopwatch.Frequency / 10; // 100 ms
                    long start = sw.ElapsedTicks;
                    long busy = period * frac / 100;
                    while (sw.ElapsedTicks - start < busy && !stopping && targetPercent > 0)
                    {
                        Thread.SpinWait(500);
                    }
                    long rest = period - (sw.ElapsedTicks - start);
                    if (rest > 0)
                    {
                        int ms = (int)(rest * 1000 / Stopwatch.Frequency);
                        if (ms > 0) Thread.Sleep(ms);
                    }
                    continue;
                }
                Thread.Sleep(20);
            }
        }
    }

    class MemoryLoad
    {
        private readonly List<byte[]> chunks = new List<byte[]>();
        private readonly object sync = new object();
        private volatile bool stopping;
        private Thread churnThread;
        private int chunkMb = 64;
        private int targetChunks;
        private int churnCount;

        public int ChunkMb { get { return chunkMb; } }
        public double AllocatedGb
        {
            get
            {
                lock (sync) { return (double)chunks.Count * chunkMb / 1024.0; }
            }
        }
        public int ChurnCount { get { return churnCount; } }

        public void Start(double targetGb)
        {
            stopping = false;
            targetChunks = (int)Math.Round(targetGb * 1024.0 / chunkMb);
            if (targetChunks < 1) return;
            churnThread = new Thread(Run);
            churnThread.IsBackground = true;
            churnThread.Start();
        }

        public void Stop()
        {
            stopping = true;
            if (churnThread != null)
            {
                try { churnThread.Join(2000); } catch { }
                churnThread = null;
            }
            lock (sync) { chunks.Clear(); }
        }

        private byte[] AllocateChunk()
        {
            byte[] data = new byte[chunkMb * 1024 * 1024];
            for (int i = 0; i < data.Length; i += 4096)
            {
                data[i] = (byte)(i & 0xFF);
            }
            return data;
        }

        private void Run()
        {
            try
            {
                for (int i = 0; i < targetChunks && !stopping; i++)
                {
                    // Keep at least ~1.2 GB physical memory available for the OS and target app.
                    Native.MEMORYSTATUSEX mem = new Native.MEMORYSTATUSEX();
                    mem.dwLength = (uint)Marshal.SizeOf(typeof(Native.MEMORYSTATUSEX));
                    if (Native.GlobalMemoryStatusEx(ref mem))
                    {
                        double availGb = mem.ullAvailPhys / 1073741824.0;
                        if (availGb < 1.2 && i > 2) break;
                    }
                    byte[] data = AllocateChunk();
                    lock (sync) { chunks.Add(data); }
                }
                int n = 0;
                while (!stopping)
                {
                    Thread.Sleep(1000);
                    n++;
                    if (n < 300) continue; // churn every 5 minutes
                    n = 0;
                    byte[] replacement = AllocateChunk();
                    lock (sync)
                    {
                        if (chunks.Count > 0)
                        {
                            int idx = churnCount % chunks.Count;
                            chunks[idx] = replacement;
                        }
                        churnCount++;
                    }
                }
            }
            catch { }
        }
    }

    class RegSnapshot
    {
        public bool keyExisted;
        public string backupPath;
    }

    class SoakRunner
    {
        const string Inv = "en-US";
        readonly string exePath;
        readonly string probePath;
        readonly string calibratePath;
        readonly string runDir;
        readonly string targetExe;
        readonly string targetProbe;
        readonly string targetCalibrate;
        readonly string shotsDir;
        readonly string probeDir;
        readonly string loadDir;
        readonly string backupDir;
        readonly string localAppData;
        readonly string appDataDir;
        readonly string crashDir;
        readonly string vntDir;
        readonly int durationSec;
        readonly int sampleMs;
        readonly int cpuBase;
        readonly int cpuBurst;
        readonly double memGb;
        readonly bool smokeMode;
        readonly bool skipLoad;
        readonly double warmupSec;
        readonly double tailSec;
        readonly string reportScript;
        readonly int logicalCpus = Environment.ProcessorCount;

        Stopwatch sw = new Stopwatch();
        volatile bool stopRequested;
        volatile string phase = "init";
        volatile string lastAction = "";
        volatile int appPid;
        volatile bool expectTaskbarBar = true;
        volatile bool expectTemperature;
        volatile bool expectVnt;
        volatile bool explorerRestartActive;
        volatile bool vntShouldBeConnected;
        volatile bool appReady;
        string runStartIso = "";

        Process appProcess;
        int appRestarts;
        int crashCount;
        int recoveryCount;
        int gpuBurstCount;
        int netBurstCount;
        int diskBurstCount;
        int probeCount;

        StreamWriter eventsWriter;
        StreamWriter actionsWriter;
        StreamWriter logWriter;
        StreamWriter csvWriter;
        readonly object logLock = new object();

        int failCount;
        int warnCount;
        readonly List<string> failureList = new List<string>();
        readonly List<string> warningList = new List<string>();
        readonly Dictionary<string, double> alertCooldown = new Dictionary<string, double>();

        HashSet<string> knownDumps = new HashSet<string>();
        RegSnapshot regSnapshot = new RegSnapshot();
        bool vntDirExistedBefore;
        bool vntProfileBackupExists;
        bool vntTestProfileAvailable;
        string vntTestProfileId = "vnt-soak-test.toml";

        CpuLoad cpuLoad = new CpuLoad();
        MemoryLoad memLoad = new MemoryLoad();
        bool memLoadStarted;
        Thread samplerThread;

        // CPU delta state
        long prevSysIdle, prevSysKernel, prevSysUser;
        bool hasSysBaseline;
        int prevWmPid;
        long prevWmTicks, prevWmTs;
        int prevSensorPid;
        long prevSensorTicks, prevSensorTs;
        long prevHarnessTicks, prevHarnessTs;
        long prevNetRx, prevNetTx;
        long prevNetTs;
        bool hasNetBaseline;

        // Alert state
        double barMissingSince = -1;
        double sensorMissingSince = -1;
        double vntMissingSince = -1;
        double hiddenMissingSince = -1;
        double launchBaselinePriv = -1;
        double launchBaselineHandles = -1;
        int privHighSamples;
        int handleHighSamples;

        // Running stats
        double maxWmPriv, maxWmWs, maxWmHandles, maxWmGdi, maxWmUser, maxUiMs, maxSensorPriv, maxVntWs;
        double lastSysCpu;
        long sampleCount;
        double nextHourlyProgress = 600;

        readonly List<Process> loadProcesses = new List<Process>();

        public SoakRunner(string exe, string probe, string calibrate, string outDir, int duration, int sampleMsIn, double memGbIn, int cpuBaseIn, int cpuBurstIn, bool smoke, bool skipLoadIn, double warmupIn, double tailIn, string reportScriptIn)
        {
            exePath = Path.GetFullPath(exe);
            probePath = Path.GetFullPath(probe);
            calibratePath = Path.GetFullPath(calibrate);
            runDir = Path.GetFullPath(outDir);
            durationSec = duration;
            sampleMs = sampleMsIn;
            memGb = memGbIn;
            cpuBase = cpuBaseIn;
            cpuBurst = cpuBurstIn;
            smokeMode = smoke;
            skipLoad = skipLoadIn;
            warmupSec = warmupIn;
            tailSec = tailIn;
            reportScript = reportScriptIn;
            shotsDir = Path.Combine(runDir, "screenshots");
            probeDir = Path.Combine(runDir, "probes");
            loadDir = Path.Combine(runDir, "load");
            backupDir = Path.Combine(runDir, "backup");
            targetExe = Path.Combine(runDir, "target", "WindowsMonitor.exe");
            targetProbe = Path.Combine(runDir, "target", "wm_probe.exe");
            targetCalibrate = Path.Combine(runDir, "target", "wm_calibrate.exe");
            localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            appDataDir = Path.Combine(localAppData, "WindowsMonitor");
            crashDir = Path.Combine(appDataDir, "crash");
            vntDir = Path.Combine(appDataDir, "vnt");
        }

        string NowIso()
        {
            return DateTimeOffset.Now.ToString("yyyy-MM-ddTHH:mm:ss.fffzzz", CultureInfo.InvariantCulture);
        }

        static string Esc(string s)
        {
            if (s == null) return "";
            StringBuilder sb = new StringBuilder(s.Length + 16);
            foreach (char c in s)
            {
                switch (c)
                {
                    case '\\': sb.Append("\\\\"); break;
                    case '"': sb.Append("\\\""); break;
                    case '\r': sb.Append("\\r"); break;
                    case '\n': sb.Append("\\n"); break;
                    case '\t': sb.Append("\\t"); break;
                    default:
                        if (c < 0x20) sb.Append("\\u").Append(((int)c).ToString("x4"));
                        else sb.Append(c);
                        break;
                }
            }
            return sb.ToString();
        }

        static string F(double v, int digits)
        {
            if (double.IsNaN(v) || double.IsInfinity(v)) return "";
            return v.ToString("F" + digits.ToString(), CultureInfo.InvariantCulture);
        }

        void WriteLineLocked(StreamWriter w, string line)
        {
            if (w == null) return;
            try { w.WriteLine(line); w.Flush(); } catch { }
        }

        void LogEvent(string severity, string type, string message, string detail)
        {
            string line = string.Format(CultureInfo.InvariantCulture,
                "{{\"ts\":\"{0}\",\"elapsed\":{1},\"severity\":\"{2}\",\"type\":\"{3}\",\"message\":\"{4}\",\"detail\":\"{5}\"}}",
                NowIso(), F(sw.Elapsed.TotalSeconds, 2), severity, Esc(type), Esc(message), Esc(detail));
            lock (logLock)
            {
                WriteLineLocked(eventsWriter, line);
                WriteLineLocked(logWriter, string.Format(CultureInfo.InvariantCulture, "[{0}] {1} {2}: {3}{4}",
                    NowIso(), severity.ToUpperInvariant(), type, message, string.IsNullOrEmpty(detail) ? "" : " | " + detail));
                if (severity == "fail")
                {
                    failCount++;
                    failureList.Add(type + ": " + message + (string.IsNullOrEmpty(detail) ? "" : " | " + detail));
                }
                else if (severity == "warn")
                {
                    warnCount++;
                    warningList.Add(type + ": " + message + (string.IsNullOrEmpty(detail) ? "" : " | " + detail));
                }
            }
        }

        void Fail(string type, string message, string detail)
        {
            LogEvent("fail", type, message, detail);
        }

        void Warn(string type, string message, string detail)
        {
            LogEvent("warn", type, message, detail);
        }

        bool WarnCooldown(string key, double cooldownSec, string type, string message, string detail)
        {
            double now = sw.Elapsed.TotalSeconds;
            lock (alertCooldown)
            {
                double last;
                if (alertCooldown.TryGetValue(key, out last) && now - last < cooldownSec) return false;
                alertCooldown[key] = now;
            }
            Warn(type, message, detail);
            return true;
        }

        void LogAction(string action, bool ok, double latencyMs, string detail)
        {
            string line = string.Format(CultureInfo.InvariantCulture,
                "{{\"ts\":\"{0}\",\"elapsed\":{1},\"action\":\"{2}\",\"ok\":{3},\"latency_ms\":{4},\"detail\":\"{5}\"}}",
                NowIso(), F(sw.Elapsed.TotalSeconds, 2), Esc(action), ok ? "true" : "false", F(latencyMs, 1), Esc(detail));
            lock (logLock)
            {
                WriteLineLocked(actionsWriter, line);
                WriteLineLocked(logWriter, string.Format(CultureInfo.InvariantCulture, "[{0}] ACTION {1}: ok={2} {3}ms {4}",
                    NowIso(), action, ok, F(latencyMs, 1), detail));
            }
            lastAction = action;
            if (!ok) Fail("action_failed", action, detail);
        }

        bool RunAction(string name, Func<string> body)
        {
            Stopwatch a = Stopwatch.StartNew();
            try
            {
                string detail = body();
                LogAction(name, true, a.Elapsed.TotalMilliseconds, detail);
                return true;
            }
            catch (Exception ex)
            {
                LogAction(name, false, a.Elapsed.TotalMilliseconds, ex.GetType().Name + ": " + ex.Message);
                return false;
            }
        }

        void SetPhase(string p)
        {
            if (phase != p)
            {
                phase = p;
                LogEvent("info", "phase", "phase=" + p, "");
            }
        }

        // ---------------- setup / cleanup ----------------

        public int Run()
        {
            try
            {
                Directory.CreateDirectory(runDir);
                Directory.CreateDirectory(shotsDir);
                Directory.CreateDirectory(probeDir);
                Directory.CreateDirectory(loadDir);
                Directory.CreateDirectory(backupDir);
                Directory.CreateDirectory(Path.GetDirectoryName(targetExe));

                string ts = DateTime.Now.ToString("yyyyMMdd-HHmmss");
                eventsWriter = new StreamWriter(Path.Combine(runDir, "events.jsonl"), false, new UTF8Encoding(false));
                actionsWriter = new StreamWriter(Path.Combine(runDir, "actions.jsonl"), false, new UTF8Encoding(false));
                logWriter = new StreamWriter(Path.Combine(runDir, "harness.log"), false, new UTF8Encoding(false));
                csvWriter = new StreamWriter(Path.Combine(runDir, "metrics.csv"), false, new UTF8Encoding(false));
                csvWriter.WriteLine("ts,elapsed_s,phase,wm_pid,wm_alive,wm_exit_code,wm_cpu_single,wm_cpu_total,wm_ws_mb,wm_priv_mb,wm_handles,wm_threads,wm_gdi,wm_user,wm_ui_ms,wm_ui_ok,sensor_count,sensor_pid,sensor_cpu_single,sensor_ws_mb,sensor_priv_mb,sensor_handles,vnt_count,vnt_pid,vnt_ws_mb,vnt_priv_mb,vnt_handles,hidden_ok,flyout_visible,flyout_h_dip,taskbar_bars,taskbar_bar_w_dip,sys_cpu,sys_mem_used_pct,sys_avail_mb,sys_commit_mb,disk_free_gb,net_rx_kbps,net_tx_kbps,cpu_target,mem_alloc_gb,harness_cpu_single,harness_priv_mb,crash_dumps,appdata_tmp_dirs,recoveries,note");

                LogEvent("info", "harness_start", "soak harness starting", string.Format(CultureInfo.InvariantCulture,
                    "duration={0}s sample={1}ms mem={2}GB cpu={3}/{4} smoke={5} logicalCpus={6} target={7}",
                    durationSec, sampleMs, memGb, cpuBase, cpuBurst, smokeMode, logicalCpus, exePath));
                runStartIso = NowIso();

                PrepareTargets();
                BackupSettings();
                PrepareVnt();
                KillExistingAppProcesses();
                SnapshotCrashDumps();

                cpuLoad.Start();

                sw.Start();
                SetPhase("warmup");
                LaunchApp("initial");
                if (smokeMode) RunSmoke();
                else RunFull();

                SetPhase("cleanup");
                FinishCleanup();
                WriteSummary(true);
                LogEvent("info", "harness_end", "soak harness finished", string.Format(CultureInfo.InvariantCulture,
                    "failures={0} warnings={1}", failCount, warnCount));
                CloseWriters();
                RunReportScript();
                return failCount == 0 ? 0 : 2;
            }
            catch (Exception ex)
            {
                try { LogEvent("fail", "harness_exception", ex.GetType().Name + ": " + ex.Message, ex.StackTrace ?? ""); } catch { }
                try { FinishCleanup(); WriteSummary(false); } catch { }
                return 3;
            }
            finally
            {
                CloseWriters();
            }
        }

        void CloseWriters()
        {
            lock (logLock)
            {
                try { if (eventsWriter != null) eventsWriter.Dispose(); } catch { }
                try { if (actionsWriter != null) actionsWriter.Dispose(); } catch { }
                try { if (logWriter != null) logWriter.Dispose(); } catch { }
                try { if (csvWriter != null) csvWriter.Dispose(); } catch { }
                eventsWriter = null; actionsWriter = null; logWriter = null; csvWriter = null;
            }
        }

        void PrepareTargets()
        {
            File.Copy(exePath, targetExe, true);
            if (File.Exists(probePath)) File.Copy(probePath, targetProbe, true);
            if (File.Exists(calibratePath)) File.Copy(calibratePath, targetCalibrate, true);
            string hash = "";
            using (System.Security.Cryptography.SHA256 sha = System.Security.Cryptography.SHA256.Create())
            using (FileStream fs = File.OpenRead(targetExe))
            {
                hash = BitConverter.ToString(sha.ComputeHash(fs)).Replace("-", "").ToLowerInvariant();
            }
            LogEvent("info", "target", "target executable prepared", "sha256=" + hash + " size=" + new FileInfo(targetExe).Length);
        }

        void BackupSettings()
        {
            string keyPath = "Software\\WindowsMonitor";
            using (RegistryKey key = Registry.CurrentUser.OpenSubKey(keyPath))
            {
                regSnapshot.keyExisted = key != null;
            }
            regSnapshot.backupPath = Path.Combine(backupDir, "settings.reg");
            string regExe = Path.Combine(Environment.SystemDirectory, "reg.exe");
            if (regSnapshot.keyExisted)
            {
                RunHidden(regExe, string.Format("export \"HKCU\\{0}\" \"{1}\" /y", keyPath, regSnapshot.backupPath), 10000);
            }
            LogEvent("info", "settings_backup", "HKCU settings backup", "existed=" + regSnapshot.keyExisted + " path=" + regSnapshot.backupPath);
        }

        void RestoreSettings()
        {
            string keyPath = "Software\\WindowsMonitor";
            string regExe = Path.Combine(Environment.SystemDirectory, "reg.exe");
            if (regSnapshot.keyExisted && File.Exists(regSnapshot.backupPath))
            {
                RunHidden(regExe, string.Format("delete \"HKCU\\{0}\" /f", keyPath), 10000);
                RunHidden(regExe, string.Format("import \"{0}\"", regSnapshot.backupPath), 10000);
                LogEvent("info", "settings_restore", "HKCU settings restored", regSnapshot.backupPath);
            }
            else if (!regSnapshot.keyExisted)
            {
                RunHidden(regExe, string.Format("delete \"HKCU\\{0}\" /f", keyPath), 10000);
                LogEvent("info", "settings_restore", "HKCU settings key removed (did not exist before run)", "");
            }
        }

        int RunHidden(string fileName, string args, int timeoutMs)
        {
            try
            {
                ProcessStartInfo psi = new ProcessStartInfo(fileName, args);
                psi.UseShellExecute = false;
                psi.CreateNoWindow = true;
                psi.RedirectStandardOutput = true;
                psi.RedirectStandardError = true;
                using (Process p = Process.Start(psi))
                {
                    string so = p.StandardOutput.ReadToEnd();
                    string se = p.StandardError.ReadToEnd();
                    if (!p.WaitForExit(timeoutMs)) { try { p.Kill(); } catch { } return -1; }
                    return p.ExitCode;
                }
            }
            catch { return -1; }
        }

        void PrepareVnt()
        {
            vntDirExistedBefore = Directory.Exists(vntDir);
            string profilesPath = Path.Combine(vntDir, "profiles.json");
            vntProfileBackupExists = File.Exists(profilesPath);
            if (vntProfileBackupExists)
            {
                File.Copy(profilesPath, Path.Combine(backupDir, "profiles.json"), true);
            }
            if (!vntProfileBackupExists)
            {
                Directory.CreateDirectory(vntDir);
                string rand = Guid.NewGuid().ToString("N");
                string code = "wmsoak" + rand.Substring(0, 8);
                string pass = "soak" + rand.Substring(8, 8);
                string json = string.Format(CultureInfo.InvariantCulture,
                    "{{\"version\":1,\"profiles\":[{{\"id\":\"{0}\",\"name\":\"Soak Test\",\"servers\":[\"tcp://vnt2.rustvnt.com:29872\"],\"networkCode\":\"{1}\",\"password\":\"{2}\",\"deviceName\":\"soak-win\",\"ip\":\"\",\"mtu\":\"\",\"mode\":\"no\",\"autoConnect\":false}}]}}",
                    vntTestProfileId, code, pass);
                File.WriteAllText(profilesPath, json, new UTF8Encoding(false));
                vntTestProfileAvailable = true;
                LogEvent("info", "vnt_profile", "created temporary VNT test profile", "networkCode=" + code + " mode=no server=tcp://vnt2.rustvnt.com:29872");
            }
            else
            {
                vntTestProfileAvailable = false;
                LogEvent("warn", "vnt_profile", "existing VNT profiles.json found; VNT profile actions will be skipped to avoid modifying user data", "");
            }
        }

        void RestoreVnt()
        {
            try
            {
                string profilesPath = Path.Combine(vntDir, "profiles.json");
                if (vntProfileBackupExists)
                {
                    File.Copy(Path.Combine(backupDir, "profiles.json"), profilesPath, true);
                    LogEvent("info", "vnt_restore", "existing VNT profiles.json restored", profilesPath);
                }
                else if (vntTestProfileAvailable)
                {
                    // The test created the whole vnt directory; remove it to leave the machine as found.
                    if (Directory.Exists(vntDir)) Directory.Delete(vntDir, true);
                    LogEvent("info", "vnt_restore", "temporary VNT data directory removed", vntDir);
                }
            }
            catch (Exception ex)
            {
                Warn("vnt_restore", "failed to restore VNT data", ex.Message);
            }
        }

        void KillExistingAppProcesses()
        {
            string[] names = new string[] { "WindowsMonitor", "WindowsMonitor.SensorHost", "vnt2_web" };
            foreach (string name in names)
            {
                foreach (Process p in Process.GetProcessesByName(name))
                {
                    try
                    {
                        int pid = p.Id;
                        p.Kill();
                        p.WaitForExit(3000);
                        LogEvent("info", "kill_existing", "terminated pre-existing process", name + " pid=" + pid);
                    }
                    catch { }
                }
            }
            Thread.Sleep(500);
        }

        void SnapshotCrashDumps()
        {
            knownDumps.Clear();
            try
            {
                if (Directory.Exists(crashDir))
                {
                    foreach (string f in Directory.GetFiles(crashDir, "*.dmp"))
                    {
                        knownDumps.Add(Path.GetFileName(f));
                    }
                }
            }
            catch { }
        }

        int CrashDumpCount()
        {
            try
            {
                if (!Directory.Exists(crashDir)) return 0;
                return Directory.GetFiles(crashDir, "*.dmp").Length;
            }
            catch { return 0; }
        }

        void CheckNewCrashDumps()
        {
            try
            {
                if (!Directory.Exists(crashDir)) return;
                foreach (string f in Directory.GetFiles(crashDir, "*.dmp"))
                {
                    string name = Path.GetFileName(f);
                    if (!knownDumps.Contains(name))
                    {
                        knownDumps.Add(name);
                        Fail("crash_dump", "new crash dump created", f);
                    }
                }
            }
            catch { }
        }

        // ---------------- registry helpers ----------------

        int ReadRegDword(string name, int defaultValue)
        {
            try
            {
                using (RegistryKey k = Registry.CurrentUser.OpenSubKey("Software\\WindowsMonitor"))
                {
                    if (k == null) return defaultValue;
                    object v = k.GetValue(name);
                    if (v is int) return (int)v;
                }
            }
            catch { }
            return defaultValue;
        }

        void WriteRegDword(string name, int value)
        {
            using (RegistryKey k = Registry.CurrentUser.CreateSubKey("Software\\WindowsMonitor"))
            {
                k.SetValue(name, value, RegistryValueKind.DWord);
            }
        }

        // ---------------- app lifecycle ----------------

        IntPtr FindHidden()
        {
            return Native.FindWindow("WindowsMonitor.HiddenWindow", null);
        }

        IntPtr FindFlyout()
        {
            return Native.FindWindow("WindowsMonitor.Flyout", null);
        }

        bool HiddenBelongsToApp()
        {
            IntPtr h = FindHidden();
            if (h == IntPtr.Zero) return false;
            uint pid;
            Native.GetWindowThreadProcessId(h, out pid);
            return pid == (uint)appPid;
        }

        void LaunchApp(string reason)
        {
            if (appProcess != null)
            {
                try { if (!appProcess.HasExited) return; } catch { }
            }
            Stopwatch launchSw = Stopwatch.StartNew();
            ProcessStartInfo psi = new ProcessStartInfo(targetExe);
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.WorkingDirectory = Path.GetDirectoryName(targetExe);
            psi.EnvironmentVariables["__COMPAT_LAYER"] = "RunAsInvoker";
            appReady = false;
            Process p = Process.Start(psi);
            appProcess = p;
            appPid = p.Id;
            int expectedBar = ReadRegDword("TaskbarBarEnabled", 1);
            int expectedTemp = ReadRegDword("TemperatureEnabled", 0);
            expectTaskbarBar = expectedBar != 0;
            expectTemperature = expectedTemp != 0;
            launchBaselinePriv = -1;
            launchBaselineHandles = -1;
            privHighSamples = 0;
            handleHighSamples = 0;
            barMissingSince = -1;
            sensorMissingSince = -1;
            vntMissingSince = -1;
            hiddenMissingSince = -1;

            bool ready = false;
            double readyMs = 0;
            while (launchSw.Elapsed.TotalSeconds < 30)
            {
                try { if (p.HasExited) break; } catch { }
                if (HiddenBelongsToApp())
                {
                    IntPtr r;
                    if (Native.SendMessageTimeout(FindHidden(), 0, IntPtr.Zero, IntPtr.Zero, 2, 2000, out r) != IntPtr.Zero)
                    {
                        ready = true;
                        readyMs = launchSw.Elapsed.TotalMilliseconds;
                        break;
                    }
                }
                Thread.Sleep(100);
            }
            if (!ready)
            {
                string exitInfo = "";
                try { if (p.HasExited) exitInfo = " exitCode=" + p.ExitCode; } catch { }
                Fail("app_launch", "app did not become ready within 30s", "reason=" + reason + exitInfo);
                return;
            }
            // Wait for taskbar bar and temperature helper (best effort).
            int tmpWidth = 0;
            double barWaitStart = launchSw.Elapsed.TotalSeconds;
            while (expectTaskbarBar && launchSw.Elapsed.TotalSeconds - barWaitStart < 15)
            {
                if (CountTaskbarBars(out tmpWidth) > 0) break;
                Thread.Sleep(150);
            }
            if (expectTemperature)
            {
                double tempWaitStart = launchSw.Elapsed.TotalSeconds;
                while (launchSw.Elapsed.TotalSeconds - tempWaitStart < 20)
                {
                    if (CountProcess("WindowsMonitor.SensorHost") > 0) break;
                    Thread.Sleep(200);
                }
            }
            appReady = true;
            LogEvent("info", "app_launch", "app ready", string.Format(CultureInfo.InvariantCulture,
                "reason={0} pid={1} startupMs={2:F0} taskbarExpected={3} bars={4} temperatureExpected={5} sensor={6}",
                reason, p.Id, readyMs, expectTaskbarBar, CountTaskbarBars(out tmpWidth), expectTemperature, CountProcess("WindowsMonitor.SensorHost")));
        }

        void StopApp(string reason)
        {
            if (appProcess == null) return;
            Stopwatch s = Stopwatch.StartNew();
            appReady = false;
            int pid = appPid;
            IntPtr h = FindHidden();
            if (h != IntPtr.Zero) Native.PostMessage(h, 0x0010, IntPtr.Zero, IntPtr.Zero);
            bool exited = false;
            try { exited = appProcess.WaitForExit(20000); } catch { }
            int code = -1;
            try { if (exited) code = appProcess.ExitCode; } catch { }
            if (!exited)
            {
                Fail("app_exit", "app did not exit cleanly within 20s; killing", "pid=" + pid + " reason=" + reason);
                try { appProcess.Kill(); appProcess.WaitForExit(3000); } catch { }
                try { code = appProcess.ExitCode; } catch { }
            }
            else if (code != 0)
            {
                Fail("app_exit", "app exited with non-zero code", "pid=" + pid + " code=" + code + " reason=" + reason);
            }
            appProcess = null;
            appPid = 0;
            Thread.Sleep(1500);
            int leftSensor = CountProcess("WindowsMonitor.SensorHost");
            int leftVnt = CountProcess("vnt2_web");
            if (leftSensor > 0 || leftVnt > 0)
            {
                Fail("orphan_process", "child process left behind after app exit",
                    "sensor=" + leftSensor + " vnt=" + leftVnt + " reason=" + reason);
                KillProcessesByName("WindowsMonitor.SensorHost");
                KillProcessesByName("vnt2_web");
            }
            LogEvent("info", "app_exit", "app stopped", string.Format(CultureInfo.InvariantCulture,
                "pid={0} code={1} clean={2} elapsedMs={3:F0} reason={4}", pid, code, exited && code == 0, s.Elapsed.TotalMilliseconds, reason));
        }

        void EnsureAppAlive()
        {
            if (appProcess == null) return;
            bool exited = false;
            try { exited = appProcess.HasExited; } catch { exited = true; }
            if (!exited) return;
            int code = -1;
            try { code = appProcess.ExitCode; } catch { }
            CheckNewCrashDumps();
            appReady = false;
            crashCount++;
            Fail("app_unexpected_exit", "WindowsMonitor process exited unexpectedly", "pid=" + appPid + " exitCode=" + code);
            LogEvent("info", "app_crash_context", "collecting crash context", "dumps=" + CrashDumpCount() + " wer=" + QueryWerEvents());
            appProcess = null;
            appPid = 0;
            if (crashCount > 8)
            {
                Fail("app_restart_giveup", "too many crashes; giving up", "crashes=" + crashCount);
                stopRequested = true;
                return;
            }
            Thread.Sleep(5000);
            appRestarts++;
            recoveryCount++;
            LaunchApp("crash-recovery");
            if (vntShouldBeConnected) ScheduleVntReconnect();
        }

        void RestartApp(string reason)
        {
            StopApp(reason);
            Thread.Sleep(1000);
            LaunchApp(reason);
        }

        int CountProcess(string name)
        {
            try { return Process.GetProcessesByName(name).Length; } catch { return 0; }
        }

        void KillProcessesByName(string name)
        {
            try
            {
                foreach (Process p in Process.GetProcessesByName(name))
                {
                    try { p.Kill(); } catch { }
                }
            }
            catch { }
        }

        string QueryWerEvents()
        {
            try
            {
                StringBuilder sb = new StringBuilder();
                using (EventLog log = new EventLog("Application"))
                {
                    int n = log.Entries.Count;
                    int start = Math.Max(0, n - 300);
                    for (int i = start; i < n; i++)
                    {
                        EventLogEntry e = log.Entries[i];
                        if (e.TimeGenerated < DateTime.Now.AddMinutes(-30)) continue;
                        string src = e.Source ?? "";
                        string msg = e.Message ?? "";
                        if ((src == "Application Error" || src == "Windows Error Reporting" || src == "Application Hang") &&
                            (msg.IndexOf("WindowsMonitor", StringComparison.OrdinalIgnoreCase) >= 0 || msg.IndexOf("vnt2_web", StringComparison.OrdinalIgnoreCase) >= 0))
                        {
                            sb.AppendFormat(CultureInfo.InvariantCulture, "[{0:HH:mm:ss} {1} id={2}] {3} ;; ",
                                e.TimeGenerated, src, e.InstanceId, msg.Replace("\r", " ").Replace("\n", " "));
                        }
                    }
                }
                return sb.ToString();
            }
            catch (Exception ex) { return "wer_query_failed: " + ex.Message; }
        }

        // ---------------- sampler ----------------

        void StartSampler()
        {
            samplerThread = new Thread(SamplerLoop);
            samplerThread.IsBackground = true;
            samplerThread.Priority = ThreadPriority.AboveNormal;
            samplerThread.Start();
        }

        void StopSampler()
        {
            stopRequested = true;
            if (samplerThread != null)
            {
                try { samplerThread.Join(5000); } catch { }
                samplerThread = null;
            }
        }

        void SamplerLoop()
        {
            Stopwatch local = Stopwatch.StartNew();
            while (true)
            {
                try { SampleOnce(); } catch (Exception ex) { WarnCooldown("sampler_error", 30, "sampler_error", ex.GetType().Name + ": " + ex.Message, ""); }
                if (stopRequested) break;
                long wake = local.ElapsedMilliseconds + sampleMs;
                while (!stopRequested)
                {
                    long left = wake - local.ElapsedMilliseconds;
                    if (left <= 0) break;
                    Thread.Sleep((int)Math.Min(left, 100));
                }
                if (stopRequested)
                {
                    try { SampleOnce(); } catch { }
                    break;
                }
            }
        }

        static ulong FileTimeToU64(Native.FILETIME ft)
        {
            return ((ulong)ft.HighDateTime << 32) | ft.LowDateTime;
        }

        void SampleOnce()
        {
            double elapsed = sw.Elapsed.TotalSeconds;
            string ts = NowIso();
            double sampleTs = Stopwatch.GetTimestamp();
            double sampleFreq = Stopwatch.Frequency;
            double dtHarness = prevHarnessTs > 0 ? (sampleTs - prevHarnessTs) / sampleFreq : 0;

            // System CPU
            double sysCpu = 0;
            Native.FILETIME idle, kernel, user;
            if (Native.GetSystemTimes(out idle, out kernel, out user))
            {
                long i = (long)FileTimeToU64(idle), k = (long)FileTimeToU64(kernel), u = (long)FileTimeToU64(user);
                if (hasSysBaseline)
                {
                    long di = i - prevSysIdle, dk = k - prevSysKernel, du = u - prevSysUser;
                    long total = dk + du;
                    if (total > 0) sysCpu = Math.Max(0, Math.Min(100, (total - di) * 100.0 / total));
                }
                prevSysIdle = i; prevSysKernel = k; prevSysUser = u; hasSysBaseline = true;
            }
            lastSysCpu = sysCpu;

            // Memory / commit
            double memUsedPct = 0, memAvailMb = 0, commitMb = 0;
            Native.MEMORYSTATUSEX mem = new Native.MEMORYSTATUSEX();
            mem.dwLength = (uint)Marshal.SizeOf(typeof(Native.MEMORYSTATUSEX));
            if (Native.GlobalMemoryStatusEx(ref mem))
            {
                if (mem.ullTotalPhys > 0)
                {
                    memUsedPct = (mem.ullTotalPhys - mem.ullAvailPhys) * 100.0 / mem.ullTotalPhys;
                }
                memAvailMb = mem.ullAvailPhys / 1048576.0;
                if (mem.ullTotalPageFile > mem.ullAvailPageFile)
                {
                    commitMb = (mem.ullTotalPageFile - mem.ullAvailPageFile) / 1048576.0;
                }
            }

            // Disk free
            double diskFreeGb = 0;
            try
            {
                string root = Path.GetPathRoot(runDir);
                DriveInfo di = new DriveInfo(root);
                diskFreeGb = di.AvailableFreeSpace / 1073741824.0;
            }
            catch { }

            // Network rates
            double netRxKbps = 0, netTxKbps = 0;
            try
            {
                long rx = 0, tx = 0;
                foreach (NetworkInterface ni in NetworkInterface.GetAllNetworkInterfaces())
                {
                    if (ni.OperationalStatus != OperationalStatus.Up) continue;
                    if (ni.NetworkInterfaceType == NetworkInterfaceType.Loopback) continue;
                    try
                    {
                        IPv4InterfaceStatistics s4 = ni.GetIPv4Statistics();
                        rx += s4.BytesReceived;
                        tx += s4.BytesSent;
                    }
                    catch { }
                }
                long nowTs = Stopwatch.GetTimestamp();
                if (hasNetBaseline && nowTs > prevNetTs)
                {
                    double sec = (nowTs - prevNetTs) / (double)Stopwatch.Frequency;
                    if (sec > 0)
                    {
                        netRxKbps = (rx - prevNetRx) / 1024.0 / sec;
                        netTxKbps = (tx - prevNetTx) / 1024.0 / sec;
                    }
                }
                prevNetRx = rx; prevNetTx = tx; prevNetTs = nowTs; hasNetBaseline = true;
            }
            catch { }

            // App process
            int pid = appPid;
            bool wmAlive = false;
            int wmExitCode = 0;
            double wmCpuSingle = 0, wmCpuTotal = 0, wmWs = 0, wmPriv = 0;
            int wmHandles = 0, wmThreads = 0, wmGdi = -1, wmUser = -1;
            if (pid > 0)
            {
                try
                {
                    using (Process p = Process.GetProcessById(pid))
                    {
                        wmAlive = true;
                        wmWs = p.WorkingSet64 / 1048576.0;
                        wmPriv = p.PrivateMemorySize64 / 1048576.0;
                        wmHandles = p.HandleCount;
                        wmThreads = p.Threads.Count;
                        long ticks = p.TotalProcessorTime.Ticks;
                        if (prevWmPid == pid && prevWmTs > 0)
                        {
                            double sec = (sampleTs - prevWmTs) / sampleFreq;
                            if (sec > 0)
                            {
                                wmCpuSingle = Math.Max(0, (ticks - prevWmTicks) / 1e7 / sec * 100.0);
                                wmCpuTotal = wmCpuSingle / logicalCpus;
                            }
                        }
                        prevWmPid = pid; prevWmTicks = ticks; prevWmTs = (long)sampleTs;
                    }
                }
                catch
                {
                    wmAlive = false;
                    try { if (appProcess != null && appProcess.HasExited) wmExitCode = appProcess.ExitCode; } catch { }
                }
                wmGdi = GetGuiResourceCount(pid, 0);
                wmUser = GetGuiResourceCount(pid, 1);
            }
            if (!wmAlive)
            {
                prevWmPid = 0; prevWmTicks = 0; prevWmTs = 0;
            }

            // SensorHost
            int sensorCount = 0, sensorPid = 0, sensorHandles = 0;
            double sensorCpu = 0, sensorWs = 0, sensorPriv = 0;
            Process[] sensors = null;
            try { sensors = Process.GetProcessesByName("WindowsMonitor.SensorHost"); sensorCount = sensors.Length; } catch { }
            if (sensors != null && sensors.Length > 0)
            {
                Process sp = sensors[0];
                try
                {
                    sensorPid = sp.Id;
                    sensorWs = sp.WorkingSet64 / 1048576.0;
                    sensorPriv = sp.PrivateMemorySize64 / 1048576.0;
                    sensorHandles = sp.HandleCount;
                    long ticks = sp.TotalProcessorTime.Ticks;
                    if (prevSensorPid == sensorPid && prevSensorTs > 0)
                    {
                        double sec = (sampleTs - prevSensorTs) / sampleFreq;
                        if (sec > 0) sensorCpu = Math.Max(0, (ticks - prevSensorTicks) / 1e7 / sec * 100.0);
                    }
                    prevSensorPid = sensorPid; prevSensorTicks = ticks; prevSensorTs = (long)sampleTs;
                }
                catch { }
                for (int i = 0; i < sensors.Length; i++) { try { sensors[i].Dispose(); } catch { } }
            }
            else
            {
                prevSensorPid = 0; prevSensorTicks = 0; prevSensorTs = 0;
            }

            // vnt2_web
            int vntCount = 0, vntPid = 0, vntHandles = 0;
            double vntWs = 0, vntPriv = 0;
            Process[] vnts = null;
            try { vnts = Process.GetProcessesByName("vnt2_web"); vntCount = vnts.Length; } catch { }
            if (vnts != null && vnts.Length > 0)
            {
                try
                {
                    vntPid = vnts[0].Id;
                    vntWs = vnts[0].WorkingSet64 / 1048576.0;
                    vntPriv = vnts[0].PrivateMemorySize64 / 1048576.0;
                    vntHandles = vnts[0].HandleCount;
                }
                catch { }
                for (int i = 0; i < vnts.Length; i++) { try { vnts[i].Dispose(); } catch { } }
            }

            // Harness self
            double harnessCpu = 0, harnessPriv = 0;
            try
            {
                Process hp = Process.GetCurrentProcess();
                harnessPriv = hp.PrivateMemorySize64 / 1048576.0;
                long ticks = hp.TotalProcessorTime.Ticks;
                if (prevHarnessTs > 0 && dtHarness > 0)
                {
                    harnessCpu = Math.Max(0, (ticks - prevHarnessTicks) / 1e7 / dtHarness * 100.0);
                }
                prevHarnessTicks = ticks; prevHarnessTs = (long)sampleTs;
            }
            catch { }

            // UI latency / windows
            int hiddenOk = 0, flyoutVisible = 0, flyoutHDip = 0, uiOk = 0;
            double uiMs = 0;
            IntPtr hidden = FindHidden();
            if (hidden != IntPtr.Zero)
            {
                uint wpid;
                Native.GetWindowThreadProcessId(hidden, out wpid);
                if (wpid == (uint)pid && pid > 0)
                {
                    hiddenOk = 1;
                    Stopwatch u = Stopwatch.StartNew();
                    IntPtr result;
                    IntPtr ok = Native.SendMessageTimeout(hidden, 0, IntPtr.Zero, IntPtr.Zero, 2, 3000, out result);
                    uiMs = u.Elapsed.TotalMilliseconds;
                    uiOk = ok != IntPtr.Zero ? 1 : 0;
                }
            }
            IntPtr flyout = FindFlyout();
            if (flyout != IntPtr.Zero && Native.IsWindowVisible(flyout))
            {
                flyoutVisible = 1;
                Native.RECT fr;
                if (Native.GetWindowRect(flyout, out fr))
                {
                    double scale = 1.0;
                    uint dpi = Native.GetDpiForWindow(flyout);
                    if (dpi >= 96) scale = dpi / 96.0;
                    flyoutHDip = (int)Math.Round((fr.Bottom - fr.Top) / scale);
                }
            }
            int barCount = 0, barWidthDip = 0;
            barCount = CountTaskbarBars(out barWidthDip);

            // Crash dumps / appdata temp dirs
            CheckNewCrashDumps();
            int dumpCount = CrashDumpCount();
            int tmpDirs = 0;
            try
            {
                if (Directory.Exists(appDataDir))
                {
                    tmpDirs = Directory.GetDirectories(appDataDir, "wm-payload-tmp-*").Length;
                }
            }
            catch { }

            // Stats
            if (wmAlive)
            {
                if (wmPriv > maxWmPriv) maxWmPriv = wmPriv;
                if (wmWs > maxWmWs) maxWmWs = wmWs;
                if (wmHandles > maxWmHandles) maxWmHandles = wmHandles;
                if (wmGdi > maxWmGdi) maxWmGdi = wmGdi;
                if (wmUser > maxWmUser) maxWmUser = wmUser;
            }
            if (uiMs > maxUiMs) maxUiMs = uiMs;
            if (sensorPriv > maxSensorPriv) maxSensorPriv = sensorPriv;
            if (vntWs > maxVntWs) maxVntWs = vntWs;

            // Health checks
            if (pid > 0 && wmAlive && appReady)
            {
                if (hiddenOk == 0)
                {
                    if (hiddenMissingSince < 0) hiddenMissingSince = elapsed;
                    else if (elapsed - hiddenMissingSince > 5)
                        Fail("hidden_window_missing", "hidden window missing while process is alive", "pid=" + pid);
                }
                else hiddenMissingSince = -1;

                if (hiddenOk == 1 && uiOk == 0)
                {
                    Fail("ui_unresponsive", "SendMessageTimeout(WM_NULL) timed out", "pid=" + pid + " timeoutMs=" + F(uiMs, 0));
                }
                else if (uiOk == 1 && uiMs > 1500)
                {
                    WarnCooldown("ui_slow", 60, "ui_slow", "UI thread latency high", "latencyMs=" + F(uiMs, 1));
                }

                if (wmPriv > 150) WarnCooldown("priv_high", 600, "resource_high", "private bytes above 150 MB", "privMB=" + F(wmPriv, 1));
                if (wmWs > 300) WarnCooldown("ws_high", 600, "resource_high", "working set above 300 MB", "wsMB=" + F(wmWs, 1));
                if (wmHandles > 1500) WarnCooldown("handles_high", 600, "resource_high", "handle count above 1500", "handles=" + wmHandles);
                if (wmGdi > 500) WarnCooldown("gdi_high", 600, "resource_high", "GDI objects above 500", "gdi=" + wmGdi);
                if (wmUser > 500) WarnCooldown("user_high", 600, "resource_high", "USER objects above 500", "user=" + wmUser);

                // Simple launch-relative growth check after 60s.
                if (elapsed > 60 && launchBaselinePriv < 0)
                {
                    launchBaselinePriv = wmPriv;
                    launchBaselineHandles = wmHandles;
                }
                if (launchBaselinePriv > 0 && wmPriv > launchBaselinePriv + 40)
                {
                    privHighSamples++;
                    if (privHighSamples == 15) Warn("memory_growth", "private bytes grew by >40 MB from post-warmup baseline", "baseMB=" + F(launchBaselinePriv, 1) + " nowMB=" + F(wmPriv, 1));
                }
                else privHighSamples = 0;
                if (launchBaselineHandles > 0 && wmHandles > launchBaselineHandles + 300)
                {
                    handleHighSamples++;
                    if (handleHighSamples == 15) Warn("handle_growth", "handle count grew by >300 from post-warmup baseline", "base=" + F(launchBaselineHandles, 0) + " now=" + wmHandles);
                }
                else handleHighSamples = 0;
            }

            if (expectTaskbarBar && !explorerRestartActive && pid > 0 && wmAlive)
            {
                if (barCount == 0)
                {
                    if (barMissingSince < 0) barMissingSince = elapsed;
                    else if (elapsed - barMissingSince > 20)
                        WarnCooldown("bar_missing", 300, "taskbar_bar_missing", "taskbar bar window missing while expected", "missingFor=" + F(elapsed - barMissingSince, 0) + "s");
                }
                else barMissingSince = -1;
            }
            else barMissingSince = -1;

            if (expectTemperature && pid > 0 && wmAlive)
            {
                if (sensorCount == 0)
                {
                    if (sensorMissingSince < 0) sensorMissingSince = elapsed;
                    else if (elapsed - sensorMissingSince > 25)
                        WarnCooldown("sensor_missing", 300, "sensor_missing", "SensorHost missing while temperature enabled", "missingFor=" + F(elapsed - sensorMissingSince, 0) + "s");
                }
                else sensorMissingSince = -1;
            }
            else sensorMissingSince = -1;

            if (expectVnt && pid > 0 && wmAlive)
            {
                if (vntCount == 0)
                {
                    if (vntMissingSince < 0) vntMissingSince = elapsed;
                    else if (elapsed - vntMissingSince > 20)
                        WarnCooldown("vnt_missing", 300, "vnt_missing", "vnt2_web missing while VNT connection expected", "missingFor=" + F(elapsed - vntMissingSince, 0) + "s");
                }
                else vntMissingSince = -1;
            }
            else vntMissingSince = -1;

            // CSV row
            string note = lastAction;
            if (note == null) note = "";
            note = note.Replace(",", ";");
            string row = string.Join(",", new string[] {
                ts, F(elapsed, 2), Esc(phase), pid.ToString(CultureInfo.InvariantCulture), wmAlive ? "1" : "0",
                wmAlive ? "" : wmExitCode.ToString(CultureInfo.InvariantCulture),
                F(wmCpuSingle, 3), F(wmCpuTotal, 3), F(wmWs, 2), F(wmPriv, 2), wmHandles.ToString(CultureInfo.InvariantCulture),
                wmThreads.ToString(CultureInfo.InvariantCulture), wmGdi.ToString(CultureInfo.InvariantCulture), wmUser.ToString(CultureInfo.InvariantCulture),
                F(uiMs, 1), uiOk.ToString(CultureInfo.InvariantCulture),
                sensorCount.ToString(CultureInfo.InvariantCulture), sensorPid.ToString(CultureInfo.InvariantCulture), F(sensorCpu, 3),
                F(sensorWs, 2), F(sensorPriv, 2), sensorHandles.ToString(CultureInfo.InvariantCulture),
                vntCount.ToString(CultureInfo.InvariantCulture), vntPid.ToString(CultureInfo.InvariantCulture), F(vntWs, 2), F(vntPriv, 2), vntHandles.ToString(CultureInfo.InvariantCulture),
                hiddenOk.ToString(CultureInfo.InvariantCulture), flyoutVisible.ToString(CultureInfo.InvariantCulture), flyoutHDip.ToString(CultureInfo.InvariantCulture),
                barCount.ToString(CultureInfo.InvariantCulture), barWidthDip.ToString(CultureInfo.InvariantCulture),
                F(sysCpu, 2), F(memUsedPct, 2), F(memAvailMb, 1), F(commitMb, 1), F(diskFreeGb, 2), F(netRxKbps, 1), F(netTxKbps, 1),
                cpuLoad.Target.ToString(CultureInfo.InvariantCulture), F(memLoad.AllocatedGb, 2), F(harnessCpu, 3), F(harnessPriv, 2),
                dumpCount.ToString(CultureInfo.InvariantCulture), tmpDirs.ToString(CultureInfo.InvariantCulture), recoveryCount.ToString(CultureInfo.InvariantCulture), note
            });
            lock (logLock) { WriteLineLocked(csvWriter, row); }
            sampleCount++;

            if (elapsed >= nextHourlyProgress)
            {
                nextHourlyProgress += (smokeMode ? 30 : 600);
                string summary = string.Format(CultureInfo.InvariantCulture,
                    "progress elapsed={0:F0}s phase={1} wm={2} cpu={3:F2}% ws={4:F1}MB priv={5:F1}MB handles={6} gdi={7} user={8} ui={9:F0}ms sensor={10} vnt={11} bars={12} sysCpu={13:F1}% mem={14:F1}% fails={15} warns={16}",
                    elapsed, phase, wmAlive ? "alive" : "dead", wmCpuSingle, wmWs, wmPriv, wmHandles, wmGdi, wmUser, uiMs, sensorCount, vntCount, barCount, sysCpu, memUsedPct, failCount, warnCount);
                lock (logLock)
                {
                    WriteLineLocked(logWriter, summary);
                    try { Console.WriteLine(summary); Console.Out.Flush(); } catch { }
                }
            }
        }

        int GetGuiResourceCount(int pid, uint flags)
        {
            IntPtr h = Native.OpenProcess(0x0400, false, pid);
            if (h == IntPtr.Zero) return -1;
            try
            {
                return (int)Native.GetGuiResources(h, flags);
            }
            finally { Native.CloseHandle(h); }
        }

        int CountTaskbarBars(out int widthDip)
        {
            widthDip = 0;
            int count = 0;
            string[] hosts = new string[] { "Shell_TrayWnd", "Shell_SecondaryTrayWnd" };
            foreach (string hostClass in hosts)
            {
                IntPtr host = Native.FindWindow(hostClass, null);
                if (host == IntPtr.Zero) continue;
                int localCount = 0;
                int localWidth = 0;
                Native.EnumChildWindows(host, delegate(IntPtr h, IntPtr l)
                {
                    if (Native.WindowClass(h) == "WindowsMonitor.TaskbarBar" && Native.IsWindowVisible(h))
                    {
                        localCount++;
                        if (localWidth == 0)
                        {
                            Native.RECT r;
                            if (Native.GetWindowRect(h, out r))
                            {
                                uint dpi = Native.GetDpiForWindow(h);
                                double scale = dpi >= 96 ? dpi / 96.0 : 1.0;
                                localWidth = (int)Math.Round((r.Right - r.Left) / scale);
                            }
                        }
                    }
                    return true;
                }, IntPtr.Zero);
                count += localCount;
                if (widthDip == 0 && localWidth > 0) widthDip = localWidth;
            }
            return count;
        }

        IntPtr FindTaskbarBar()
        {
            IntPtr found = IntPtr.Zero;
            string[] hosts = new string[] { "Shell_TrayWnd", "Shell_SecondaryTrayWnd" };
            foreach (string hostClass in hosts)
            {
                if (found != IntPtr.Zero) break;
                IntPtr host = Native.FindWindow(hostClass, null);
                if (host == IntPtr.Zero) continue;
                Native.EnumChildWindows(host, delegate(IntPtr h, IntPtr l)
                {
                    if (Native.WindowClass(h) == "WindowsMonitor.TaskbarBar" && Native.IsWindowVisible(h))
                    {
                        found = h;
                        return false;
                    }
                    return true;
                }, IntPtr.Zero);
            }
            return found;
        }

        // ---------------- UI / interaction helpers ----------------

        bool WaitFor(Func<bool> cond, int timeoutMs)
        {
            Stopwatch w = Stopwatch.StartNew();
            while (w.ElapsedMilliseconds < timeoutMs)
            {
                try { if (cond()) return true; } catch { }
                Thread.Sleep(100);
            }
            try { return cond(); } catch { return false; }
        }

        bool ShowFlyout()
        {
            IntPtr hidden = FindHidden();
            if (hidden == IntPtr.Zero) return false;
            Native.PostMessage(hidden, 0x8003, IntPtr.Zero, IntPtr.Zero); // WM_APP+3
            return WaitFor(delegate { IntPtr f = FindFlyout(); return f != IntPtr.Zero && Native.IsWindowVisible(f); }, 3000);
        }

        void CloseFlyout()
        {
            IntPtr f = FindFlyout();
            if (f != IntPtr.Zero && Native.IsWindowVisible(f))
            {
                Native.PostMessage(f, 0x0010, IntPtr.Zero, IntPtr.Zero); // WM_CLOSE -> Hide
                WaitFor(delegate { IntPtr x = FindFlyout(); return x == IntPtr.Zero || !Native.IsWindowVisible(x); }, 1500);
            }
            Thread.Sleep(200);
        }

        double FlyoutScale(IntPtr f)
        {
            uint dpi = Native.GetDpiForWindow(f);
            return dpi >= 96 ? dpi / 96.0 : 1.0;
        }

        int FlyoutHeightDip(IntPtr f)
        {
            Native.RECT r;
            if (!Native.GetWindowRect(f, out r)) return 0;
            double scale = FlyoutScale(f);
            return (int)Math.Round((r.Bottom - r.Top) / scale);
        }

        bool ClickLogical(IntPtr f, double lx, double ly)
        {
            if (f == IntPtr.Zero || !Native.IsWindowVisible(f)) return false;
            double scale = FlyoutScale(f);
            int x = (int)Math.Round(lx * scale);
            int y = (int)Math.Round(ly * scale);
            Native.PostMessage(f, 0x0201, (IntPtr)1, Native.LParam(x, y));
            Thread.Sleep(30);
            Native.PostMessage(f, 0x0202, IntPtr.Zero, Native.LParam(x, y));
            Thread.Sleep(450);
            return true;
        }

        void SendKey(IntPtr f, int vk, int waitMs)
        {
            if (f == IntPtr.Zero) return;
            Native.PostMessage(f, 0x0100, (IntPtr)vk, IntPtr.Zero);
            Thread.Sleep(waitMs);
        }

        void SendFlyoutAction(int action, int value)
        {
            IntPtr hidden = FindHidden();
            if (hidden != IntPtr.Zero)
            {
                Native.PostMessage(hidden, 0x8008, (IntPtr)action, (IntPtr)value); // kFlyoutActionMessage
            }
        }

        bool CaptureFlyout(string name, out double avgLum, out int colors)
        {
            avgLum = 0; colors = 0;
            IntPtr f = FindFlyout();
            if (f == IntPtr.Zero || !Native.IsWindowVisible(f)) return false;
            Native.RECT r;
            if (!Native.GetWindowRect(f, out r)) return false;
            int w = r.Right - r.Left, h = r.Bottom - r.Top;
            if (w <= 0 || h <= 0) return false;
            string path = Path.Combine(shotsDir, name + ".png");
            try
            {
                using (Bitmap bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb))
                {
                    using (Graphics g = Graphics.FromImage(bmp))
                    {
                        IntPtr hdc = g.GetHdc();
                        bool ok;
                        try { ok = Native.PrintWindow(f, hdc, 2); }
                        finally { g.ReleaseHdc(hdc); }
                        if (!ok) return false;
                    }
                    HashSet<int> set = new HashSet<int>();
                    double sum = 0; int n = 0;
                    for (int y = 0; y < h; y += 12)
                    {
                        for (int x = 0; x < w; x += 12)
                        {
                            Color c = bmp.GetPixel(x, y);
                            int lum = (c.R * 299 + c.G * 587 + c.B * 114) / 1000;
                            sum += lum; n++;
                            if (set.Count < 5000) set.Add(c.ToArgb());
                        }
                    }
                    avgLum = n > 0 ? sum / n : 0;
                    colors = set.Count;
                    bmp.Save(path, ImageFormat.Png);
                }
                return true;
            }
            catch { return false; }
        }

        string CaptureBarHash(string saveName)
        {
            IntPtr bar = FindTaskbarBar();
            if (bar == IntPtr.Zero) return null;
            Native.RECT r;
            if (!Native.GetWindowRect(bar, out r)) return null;
            int w = r.Right - r.Left, h = r.Bottom - r.Top;
            if (w <= 0 || h <= 0) return null;
            try
            {
                using (Bitmap bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb))
                {
                    using (Graphics g = Graphics.FromImage(bmp))
                    {
                        g.CopyFromScreen(r.Left, r.Top, 0, 0, new Size(w, h));
                    }
                    ulong hash = 1469598103934665603UL;
                    for (int y = 0; y < h; y += 2)
                    {
                        for (int x = 0; x < w; x += 2)
                        {
                            int argb = bmp.GetPixel(x, y).ToArgb();
                            hash ^= (ulong)(uint)argb;
                            hash *= 1099511628211UL;
                        }
                    }
                    if (!string.IsNullOrEmpty(saveName))
                    {
                        bmp.Save(Path.Combine(shotsDir, saveName + ".png"), ImageFormat.Png);
                    }
                    return hash.ToString("x16");
                }
            }
            catch { return null; }
        }

        bool RightClickTaskbarBar()
        {
            IntPtr bar = FindTaskbarBar();
            if (bar == IntPtr.Zero) return false;
            Native.RECT r;
            if (!Native.GetWindowRect(bar, out r)) return false;
            int cx = (r.Left + r.Right) / 2;
            int cy = (r.Top + r.Bottom) / 2;
            Native.SetCursorPos(cx, cy);
            Thread.Sleep(150);
            Native.mouse_event(0x0008, 0, 0, 0, UIntPtr.Zero);
            Thread.Sleep(60);
            Native.mouse_event(0x0010, 0, 0, 0, UIntPtr.Zero);
            return WaitFor(delegate { IntPtr m = Native.FindWindow("#32768", null); return m != IntPtr.Zero && Native.IsWindowVisible(m); }, 2000);
        }

        void SendMenuKey(byte vk)
        {
            Native.keybd_event(vk, 0, 0, UIntPtr.Zero);
            Thread.Sleep(40);
            Native.keybd_event(vk, 0, 2, UIntPtr.Zero);
            Thread.Sleep(120);
        }

        bool ToggleMenuCheckItem(int downCount, string regName, int expectedValue, int waitSensorState)
        {
            if (!RightClickTaskbarBar()) return false;
            for (int i = 0; i < downCount; i++) SendMenuKey(0x28); // VK_DOWN
            SendMenuKey(0x0D); // VK_RETURN
            Thread.Sleep(600);
            if (regName != null)
            {
                if (!WaitFor(delegate { return ReadRegDword(regName, -999) == expectedValue; }, 4000)) return false;
            }
            if (waitSensorState > 0)
            {
                if (!WaitFor(delegate { return CountProcess("WindowsMonitor.SensorHost") > 0; }, 15000)) return false;
            }
            else if (waitSensorState < 0)
            {
                if (!WaitFor(delegate { return CountProcess("WindowsMonitor.SensorHost") == 0; }, 10000)) return false;
            }
            return true;
        }

        // ---------------- actions ----------------

        string ActionUiTour(bool capture)
        {
            if (!ShowFlyout()) throw new Exception("flyout did not appear");
            IntPtr f = FindFlyout();
            int mainH = FlyoutHeightDip(f);
            double lum; int colors;
            StringBuilder sb = new StringBuilder();
            sb.AppendFormat(CultureInfo.InvariantCulture, "mainH={0}", mainH);
            if (capture)
            {
                if (CaptureFlyout("main_" + Tag(), out lum, out colors)) sb.AppendFormat(CultureInfo.InvariantCulture, " mainShot(lum={0:F0},colors={1})", lum, colors);
            }
            // CPU page
            ClickLogical(f, 100, 100);
            int cpuH = FlyoutHeightDip(f);
            if (capture) CaptureFlyout("cpu_" + Tag(), out lum, out colors);
            SendKey(f, 0x1B, 250);
            // Memory page
            ClickLogical(f, 350, 100);
            int memH = FlyoutHeightDip(f);
            if (capture) CaptureFlyout("memory_" + Tag(), out lum, out colors);
            SendKey(f, 0x1B, 250);
            // GPU page
            ClickLogical(f, 100, 288);
            int gpuH = FlyoutHeightDip(f);
            if (capture) CaptureFlyout("gpu_" + Tag(), out lum, out colors);
            SendKey(f, 0x1B, 250);
            // Network page + scroll
            ClickLogical(f, 100, 411);
            int netH = FlyoutHeightDip(f);
            if (capture) CaptureFlyout("network_" + Tag(), out lum, out colors);
            SendKey(f, 0x22, 200); // PageDown
            SendKey(f, 0x22, 200);
            SendKey(f, 0x23, 250); // End
            if (capture) CaptureFlyout("network_end_" + Tag(), out lum, out colors);
            SendKey(f, 0x24, 150); // Home
            SendKey(f, 0x21, 150); // PageUp
            SendKey(f, 0x1B, 250);
            // VNT page
            ClickLogical(f, 100, 510);
            int vntH = FlyoutHeightDip(f);
            if (capture) CaptureFlyout("vnt_" + Tag(), out lum, out colors);
            SendKey(f, 0x1B, 250);
            // Settings page
            ClickLogical(f, 474, 30);
            int setH = FlyoutHeightDip(f);
            if (capture) CaptureFlyout("settings_" + Tag(), out lum, out colors);
            SendKey(f, 0x1B, 250);
            CloseFlyout();
            sb.AppendFormat(CultureInfo.InvariantCulture, " cpuH={0} memH={1} gpuH={2} netH={3} vntH={4} settingsH={5}", cpuH, memH, gpuH, netH, vntH, setH);
            if (cpuH == mainH && memH == mainH && gpuH == mainH && netH == mainH)
            {
                throw new Exception("page heights unchanged; clicks likely did not navigate");
            }
            return sb.ToString();
        }

        string ActionUiLook(int variant, bool capture)
        {
            if (!ShowFlyout()) throw new Exception("flyout did not appear");
            IntPtr f = FindFlyout();
            int mainH = FlyoutHeightDip(f);
            double lum; int colors;
            StringBuilder sb = new StringBuilder();
            sb.AppendFormat(CultureInfo.InvariantCulture, "mainH={0}", mainH);
            Thread.Sleep(3500);
            if (capture)
            {
                if (CaptureFlyout("look_main_" + Tag(), out lum, out colors))
                    sb.AppendFormat(CultureInfo.InvariantCulture, " mainLum={0:F0}", lum);
            }
            string page = "main";
            if (variant == 1)
            {
                page = "cpu";
                ClickLogical(f, 100, 100);
                Thread.Sleep(2000);
                int h = FlyoutHeightDip(f);
                if (capture) CaptureFlyout("look_cpu_" + Tag(), out lum, out colors);
                sb.AppendFormat(CultureInfo.InvariantCulture, " cpuH={0}", h);
                SendKey(f, 0x1B, 250);
            }
            else if (variant == 2)
            {
                page = "memory";
                ClickLogical(f, 350, 100);
                Thread.Sleep(2000);
                int h = FlyoutHeightDip(f);
                if (capture) CaptureFlyout("look_memory_" + Tag(), out lum, out colors);
                sb.AppendFormat(CultureInfo.InvariantCulture, " memH={0}", h);
                SendKey(f, 0x1B, 250);
            }
            else if (variant == 3)
            {
                page = "gpu";
                ClickLogical(f, 100, 288);
                Thread.Sleep(2000);
                int h = FlyoutHeightDip(f);
                if (capture) CaptureFlyout("look_gpu_" + Tag(), out lum, out colors);
                sb.AppendFormat(CultureInfo.InvariantCulture, " gpuH={0}", h);
                SendKey(f, 0x1B, 250);
            }
            else if (variant == 4)
            {
                page = "network";
                ClickLogical(f, 100, 411);
                Thread.Sleep(2000);
                SendKey(f, 0x22, 200);
                SendKey(f, 0x22, 200);
                Thread.Sleep(400);
                int h = FlyoutHeightDip(f);
                if (capture) CaptureFlyout("look_network_" + Tag(), out lum, out colors);
                sb.AppendFormat(CultureInfo.InvariantCulture, " netH={0}", h);
                SendKey(f, 0x1B, 250);
            }
            else if (variant == 5)
            {
                page = "vnt";
                ClickLogical(f, 100, 510);
                Thread.Sleep(1500);
                int h = FlyoutHeightDip(f);
                if (capture) CaptureFlyout("look_vnt_" + Tag(), out lum, out colors);
                sb.AppendFormat(CultureInfo.InvariantCulture, " vntH={0}", h);
                SendKey(f, 0x1B, 250);
            }
            Thread.Sleep(500);
            CloseFlyout();
            return page + " " + sb.ToString();
        }

        string ActionChangeSetting(string kind, int value)
        {
            if (!ShowFlyout()) throw new Exception("flyout did not appear");
            IntPtr f = FindFlyout();
            ClickLogical(f, 474, 30); // settings
            int x = 0, y = 0;
            string regName = "";
            int expected = value;
            if (kind == "theme") { x = value == 1 ? 367 : 145; y = 120; regName = "ThemePreference"; }
            else if (kind == "taskbar_mode") { x = value == 0 ? 107 : (value == 1 ? 256 : 404); y = 205; regName = "TaskbarMode"; }
            else if (kind == "interval") { x = value == 2000 ? 367 : 145; y = 375; regName = "SampleIntervalMs"; }
            else if (kind == "history") { x = value == 30 ? 145 : 367; y = 460; regName = "PanelHistorySec"; }
            else throw new Exception("unknown setting " + kind);
            ClickLogical(f, x, y);
            if (!WaitFor(delegate { return ReadRegDword(regName, -1) == expected; }, 2500))
                throw new Exception(kind + " not persisted expected=" + expected + " actual=" + ReadRegDword(regName, -1));
            Thread.Sleep(800);
            int w = 0;
            int bars = CountTaskbarBars(out w);
            double lum; int colors;
            if (kind == "theme") CaptureFlyout("setting_theme_" + value + "_" + Tag(), out lum, out colors);
            CloseFlyout();
            return string.Format(CultureInfo.InvariantCulture, "{0}={1} registry={2} bars={3} barW={4}", kind, value, ReadRegDword(regName, -1), bars, w);
        }

        string ActionPauseHold(int seconds)
        {
            if (!ShowFlyout()) throw new Exception("flyout did not appear");
            IntPtr f = FindFlyout();
            Thread.Sleep(1500);
            ClickLogical(f, 424, 30); // pause
            Thread.Sleep(800);
            string h1 = CaptureBarHash(null);
            Thread.Sleep(seconds * 1000);
            string h2 = CaptureBarHash(null);
            bool frozen = h1 != null && h2 != null && h1 == h2;
            if (h1 != null && h2 != null && !frozen)
                Warn("pause_visual", "taskbar bar pixels changed while paused", "h1=" + h1 + " h2=" + h2);
            if (!IsUiResponsive()) throw new Exception("UI unresponsive during pause");
            ClickLogical(f, 424, 30); // resume
            Thread.Sleep(1500);
            CloseFlyout();
            return string.Format(CultureInfo.InvariantCulture, "pausedFor={0}s frozen={1}", seconds, frozen);
        }

        static int tagCounter;
        string Tag()
        {
            tagCounter++;
            return ((int)sw.Elapsed.TotalSeconds).ToString("D5") + "_" + tagCounter.ToString("D3");
        }

        string ActionSettingsSweep(bool capture)
        {
            if (!ShowFlyout()) throw new Exception("flyout did not appear");
            IntPtr f = FindFlyout();
            ClickLogical(f, 474, 30); // settings
            int setH = FlyoutHeightDip(f);
            StringBuilder sb = new StringBuilder();
            sb.AppendFormat(CultureInfo.InvariantCulture, "settingsH={0}", setH);
            double lightLum = 0, darkLum = 0; int colors;
            // Theme light then dark
            ClickLogical(f, 367, 120);
            if (!WaitFor(delegate { return ReadRegDword("ThemePreference", -1) == 1; }, 1500)) throw new Exception("theme light not persisted");
            if (capture) CaptureFlyout("settings_light_" + Tag(), out lightLum, out colors);
            ClickLogical(f, 145, 120);
            if (!WaitFor(delegate { return ReadRegDword("ThemePreference", -1) == 2; }, 1500)) throw new Exception("theme dark not persisted");
            if (capture) CaptureFlyout("settings_dark_" + Tag(), out darkLum, out colors);
            if (capture)
            {
                sb.AppendFormat(CultureInfo.InvariantCulture, " lightLum={0:F0} darkLum={1:F0}", lightLum, darkLum);
                if (!(lightLum > darkLum + 25)) Warn("theme_visual", "light theme screenshot not clearly brighter than dark", "light=" + F(lightLum, 1) + " dark=" + F(darkLum, 1));
            }
            // Taskbar modes: network, hardware, all
            int[] modes = new int[] { 1, 2, 0 };
            int[] widths = new int[] { 92, 204, 306 };
            for (int i = 0; i < modes.Length; i++)
            {
                int mode = modes[i];
                double lx = mode == 1 ? 256 : (mode == 2 ? 404 : 107);
                ClickLogical(f, lx, 205);
                if (!WaitFor(delegate { return ReadRegDword("TaskbarMode", -1) == mode; }, 1500)) throw new Exception("taskbar mode " + mode + " not persisted");
                Thread.Sleep(400);
                int barW;
                CountTaskbarBars(out barW);
                sb.AppendFormat(CultureInfo.InvariantCulture, " mode{0}W={1}", mode, barW);
                if (barW != widths[i]) Warn("bar_width", "taskbar bar width mismatch for mode", "mode=" + mode + " expected=" + widths[i] + " actual=" + barW);
            }
            // Interval 2s then 1s
            ClickLogical(f, 367, 375);
            if (!WaitFor(delegate { return ReadRegDword("SampleIntervalMs", -1) == 2000; }, 1500)) throw new Exception("interval 2000 not persisted");
            ClickLogical(f, 145, 375);
            if (!WaitFor(delegate { return ReadRegDword("SampleIntervalMs", -1) == 1000; }, 1500)) throw new Exception("interval 1000 not persisted");
            // History 30 then 60
            ClickLogical(f, 145, 460);
            if (!WaitFor(delegate { return ReadRegDword("PanelHistorySec", -1) == 30; }, 1500)) throw new Exception("history 30 not persisted");
            ClickLogical(f, 367, 460);
            if (!WaitFor(delegate { return ReadRegDword("PanelHistorySec", -1) == 60; }, 1500)) throw new Exception("history 60 not persisted");
            CloseFlyout();
            return sb.ToString();
        }

        string ActionPauseResume(bool capture)
        {
            if (!ShowFlyout()) throw new Exception("flyout did not appear");
            IntPtr f = FindFlyout();
            string h1 = CaptureBarHash(null);
            Thread.Sleep(2500);
            string h2 = CaptureBarHash(null);
            bool activeChanged = h1 != null && h2 != null && h1 != h2;
            ClickLogical(f, 424, 30); // pause
            Thread.Sleep(600);
            if (capture) { double lum; int colors; CaptureFlyout("paused_" + Tag(), out lum, out colors); }
            string p1 = CaptureBarHash(null);
            Thread.Sleep(2500);
            string p2 = CaptureBarHash(null);
            bool pausedFrozen = p1 != null && p2 != null && p1 == p2;
            ClickLogical(f, 424, 30); // resume
            Thread.Sleep(600);
            string r1 = CaptureBarHash(null);
            Thread.Sleep(2500);
            string r2 = CaptureBarHash(null);
            bool resumedChanged = r1 != null && r2 != null && r1 != r2;
            CloseFlyout();
            if (p1 != null && p2 != null && !pausedFrozen)
            {
                Warn("pause_visual", "taskbar bar pixels changed while paused", "p1=" + p1 + " p2=" + p2);
            }
            return string.Format(CultureInfo.InvariantCulture, "activeChanged={0} pausedFrozen={1} resumedChanged={2}", activeChanged, pausedFrozen, resumedChanged);
        }

        string ActionRapidFlyout()
        {
            int[] xs = new int[] { 100, 350, 100, 100, 100 };
            int[] ys = new int[] { 100, 100, 288, 411, 510 };
            for (int i = 0; i < 6; i++)
            {
                if (!ShowFlyout()) throw new Exception("flyout did not appear on iteration " + i);
                IntPtr f = FindFlyout();
                ClickLogical(f, xs[i % xs.Length], ys[i % ys.Length]);
                Thread.Sleep(120);
                CloseFlyout();
                Thread.Sleep(120);
            }
            int origTheme = ReadRegDword("ThemePreference", 2);
            for (int i = 0; i < 6; i++)
            {
                SendFlyoutAction(2, (i % 2 == 0) ? 1 : 2);
                Thread.Sleep(120);
            }
            SendFlyoutAction(2, origTheme == 1 ? 1 : 2);
            Thread.Sleep(300);
            int origMode = ReadRegDword("TaskbarMode", 0);
            for (int i = 0; i < 6; i++)
            {
                SendFlyoutAction(3, (i + 1) % 3);
                Thread.Sleep(100);
            }
            SendFlyoutAction(3, origMode);
            Thread.Sleep(300);
            if (!WaitFor(delegate { return HiddenBelongsToApp() && IsUiResponsive(); }, 3000)) throw new Exception("UI not responsive after rapid actions");
            return "rapid flyout x6 + theme x6 + taskbar mode x6";
        }

        bool IsUiResponsive()
        {
            IntPtr h = FindHidden();
            if (h == IntPtr.Zero) return false;
            IntPtr result;
            return Native.SendMessageTimeout(h, 0, IntPtr.Zero, IntPtr.Zero, 2, 2000, out result) != IntPtr.Zero;
        }

        string ActionSingleInstance()
        {
            ProcessStartInfo psi = new ProcessStartInfo(targetExe);
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.WorkingDirectory = Path.GetDirectoryName(targetExe);
            psi.EnvironmentVariables["__COMPAT_LAYER"] = "RunAsInvoker";
            Process p = Process.Start(psi);
            bool exited = p.WaitForExit(10000);
            int code = -1;
            if (exited) code = p.ExitCode; else { try { p.Kill(); } catch { } }
            bool flyoutShown = WaitFor(delegate { IntPtr f = FindFlyout(); return f != IntPtr.Zero && Native.IsWindowVisible(f); }, 2500);
            CloseFlyout();
            int count = CountProcess("WindowsMonitor");
            if (!exited || code != 0) throw new Exception("second instance did not exit cleanly: exited=" + exited + " code=" + code);
            if (!flyoutShown) throw new Exception("existing instance flyout not shown by second launch");
            if (count != 1) throw new Exception("expected 1 WindowsMonitor process, found " + count);
            return "second instance exited 0, flyout shown, single process";
        }

        string ActionSuspendResume()
        {
            if (!ShowFlyout()) throw new Exception("flyout did not appear");
            IntPtr hidden = FindHidden();
            Native.PostMessage(hidden, 0x0218, (IntPtr)4, IntPtr.Zero); // PBT_APMSUSPEND
            Thread.Sleep(1500);
            IntPtr f = FindFlyout();
            bool hiddenOnSuspend = f == IntPtr.Zero || !Native.IsWindowVisible(f);
            if (!IsUiResponsive()) throw new Exception("UI unresponsive after suspend message");
            Thread.Sleep(1500);
            Native.PostMessage(hidden, 0x0218, (IntPtr)0x12, IntPtr.Zero); // PBT_APMRESUMEAUTOMATIC
            Thread.Sleep(2500);
            if (!IsUiResponsive()) throw new Exception("UI unresponsive after resume message");
            bool shown = ShowFlyout();
            CloseFlyout();
            // WTS lock/unlock path
            Native.PostMessage(hidden, 0x02B1, (IntPtr)7, IntPtr.Zero); // WTS_SESSION_LOCK
            Thread.Sleep(1200);
            Native.PostMessage(hidden, 0x02B1, (IntPtr)8, IntPtr.Zero); // WTS_SESSION_UNLOCK
            Thread.Sleep(1500);
            if (!IsUiResponsive()) throw new Exception("UI unresponsive after WTS unlock");
            if (!shown) throw new Exception("flyout could not be shown after resume");
            return "suspend/resume + lock/unlock simulated; flyoutHiddenOnSuspend=" + hiddenOnSuspend;
        }

        string ActionTemperatureToggle()
        {
            int cur = ReadRegDword("TemperatureEnabled", 0);
            int target = cur == 0 ? 1 : 0;
            bool ok = ToggleMenuCheckItem(4, "TemperatureEnabled", target, target == 1 ? 1 : -1);
            if (!ok)
            {
                // Fall back to a restart-based toggle if the desktop menu could not be driven.
                Warn("temperature_menu", "context-menu temperature toggle failed; falling back to restart", "target=" + target);
                StopApp("temperature-fallback");
                WriteRegDword("TemperatureEnabled", target);
                LaunchApp("temperature-fallback");
                if (vntShouldBeConnected) ScheduleVntReconnect();
                expectTemperature = target == 1;
                return "fallback-restart target=" + target;
            }
            expectTemperature = target == 1;
            int sensor = CountProcess("WindowsMonitor.SensorHost");
            return "menu-toggle target=" + target + " registry=" + ReadRegDword("TemperatureEnabled", -1) + " sensor=" + sensor;
        }

        string ActionTaskbarBarToggleOffAndRestart()
        {
            if (!RightClickTaskbarBar()) throw new Exception("context menu did not open on taskbar bar");
            for (int i = 0; i < 3; i++) SendMenuKey(0x28);
            SendMenuKey(0x0D);
            if (!WaitFor(delegate { return ReadRegDword("TaskbarBarEnabled", -1) == 0; }, 4000)) throw new Exception("TaskbarBarEnabled did not become 0");
            expectTaskbarBar = false;
            int bars;
            int w;
            if (!WaitFor(delegate { bars = CountTaskbarBars(out w); return bars == 0; }, 3000)) throw new Exception("taskbar bar window still present after disabling");
            Thread.Sleep(3000);
            StopApp("taskbar-disabled");
            WriteRegDword("TaskbarBarEnabled", 1);
            LaunchApp("taskbar-reenabled");
            expectTaskbarBar = true;
            if (!WaitFor(delegate { bars = CountTaskbarBars(out w); return bars > 0; }, 15000)) throw new Exception("taskbar bar did not return after restart");
            if (vntShouldBeConnected) ScheduleVntReconnect();
            return "disabled via menu, bar removed, restart re-enabled, bar restored";
        }

        double vntReconnectAt = -1;

        void ScheduleVntReconnect()
        {
            vntShouldBeConnected = false;
            vntReconnectAt = sw.Elapsed.TotalSeconds + 15;
        }

        string ActionSensorKill()
        {
            Process[] sensors = Process.GetProcessesByName("WindowsMonitor.SensorHost");
            if (sensors.Length == 0) throw new Exception("SensorHost not running");
            int oldPid = sensors[0].Id;
            foreach (Process p in sensors) { try { p.Dispose(); } catch { } }
            try
            {
                using (Process p = Process.GetProcessById(oldPid)) { p.Kill(); }
            }
            catch (Exception ex) { throw new Exception("failed to kill SensorHost: " + ex.Message); }
            Stopwatch s = Stopwatch.StartNew();
            bool recovered = WaitFor(delegate
            {
                Process[] now = Process.GetProcessesByName("WindowsMonitor.SensorHost");
                bool ok = false;
                foreach (Process p in now) { if (p.Id != oldPid) ok = true; try { p.Dispose(); } catch { } }
                return ok;
            }, 25000);
            if (!recovered) throw new Exception("SensorHost did not recover within 25s after kill (oldPid=" + oldPid + ")");
            return string.Format(CultureInfo.InvariantCulture, "killed pid={0} recoveredMs={1:F0}", oldPid, s.Elapsed.TotalMilliseconds);
        }

        string ActionExplorerRestart()
        {
            explorerRestartActive = true;
            try
            {
                Process[] old = Process.GetProcessesByName("explorer");
                int oldPid = old.Length > 0 ? old[0].Id : 0;
                foreach (Process p in old) { try { p.Kill(); } catch { } try { p.Dispose(); } catch { } }
                Stopwatch s = Stopwatch.StartNew();
                bool tray = WaitFor(delegate { return Native.FindWindow("Shell_TrayWnd", null) != IntPtr.Zero && Process.GetProcessesByName("explorer").Length > 0; }, 20000);
                if (!tray)
                {
                    try { Process.Start("explorer.exe"); } catch { }
                    tray = WaitFor(delegate { return Native.FindWindow("Shell_TrayWnd", null) != IntPtr.Zero; }, 20000);
                }
                if (!tray) throw new Exception("Explorer/Shell_TrayWnd did not return");
                bool bars = true;
                if (expectTaskbarBar)
                {
                    bars = WaitFor(delegate { int w; return CountTaskbarBars(out w) > 0; }, 30000);
                }
                if (!bars) throw new Exception("taskbar bar did not recover after Explorer restart");
                if (!WaitFor(IsUiResponsive, 5000)) throw new Exception("app UI unresponsive after Explorer restart");
                int tmpW;
                return string.Format(CultureInfo.InvariantCulture, "oldExplorerPid={0} recoveryMs={1:F0} bars={2}", oldPid, s.Elapsed.TotalMilliseconds, CountTaskbarBars(out tmpW));
            }
            finally
            {
                explorerRestartActive = false;
            }
        }

        string ActionVntConnect()
        {
            if (!vntTestProfileAvailable) return "skipped (no test profile)";
            if (!ShowFlyout()) throw new Exception("flyout did not appear");
            IntPtr f = FindFlyout();
            ClickLogical(f, 100, 510);
            Thread.Sleep(500);
            SendFlyoutAction(8, 0); // VntConnect
            bool started = WaitFor(delegate { return CountProcess("vnt2_web") > 0; }, 15000);
            Thread.Sleep(2500);
            double lum; int colors;
            CaptureFlyout("vnt_connected_" + Tag(), out lum, out colors);
            CloseFlyout();
            if (!started) throw new Exception("vnt2_web did not start within 15s");
            expectVnt = true;
            vntShouldBeConnected = true;
            vntReconnectAt = -1;
            return "vnt2_web started pid=" + FirstPid("vnt2_web") + " consoleLog=" + VntLogTail();
        }

        string ActionVntRestart()
        {
            if (!vntTestProfileAvailable) return "skipped (no test profile)";
            SendFlyoutAction(10, 0); // VntRestart
            Thread.Sleep(3500);
            if (CountProcess("vnt2_web") == 0) throw new Exception("vnt2_web not running after restart");
            if (!IsUiResponsive()) throw new Exception("UI unresponsive after VNT restart");
            return "vnt2_web pid=" + FirstPid("vnt2_web") + " consoleLog=" + VntLogTail();
        }

        string ActionVntDisconnect()
        {
            if (!vntTestProfileAvailable) return "skipped (no test profile)";
            SendFlyoutAction(9, 0); // VntDisconnect
            Thread.Sleep(2000);
            expectVnt = false;
            vntShouldBeConnected = false;
            return "disconnect requested; vnt2_web still running=" + (CountProcess("vnt2_web") > 0) + " (idle reclaim expected after 5 min)";
        }

        string ActionProbe()
        {
            if (!File.Exists(targetProbe)) return "probe missing";
            probeCount++;
            ProcessStartInfo psi = new ProcessStartInfo(targetProbe);
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.RedirectStandardOutput = true;
            psi.RedirectStandardError = true;
            psi.WorkingDirectory = Path.GetDirectoryName(targetProbe);
            using (Process p = Process.Start(psi))
            {
                string so = p.StandardOutput.ReadToEnd();
                string se = p.StandardError.ReadToEnd();
                if (!p.WaitForExit(30000))
                {
                    try { p.Kill(); } catch { }
                    throw new Exception("wm_probe timed out");
                }
                string path = Path.Combine(probeDir, "probe_" + probeCount.ToString("D3") + "_" + ((int)sw.Elapsed.TotalSeconds).ToString("D5") + ".txt");
                File.WriteAllText(path, so + "\n--- stderr ---\n" + se, new UTF8Encoding(false));
                bool ok = p.ExitCode == 0 && so.IndexOf("sampled=", StringComparison.Ordinal) >= 0 && so.IndexOf("network sampled=", StringComparison.Ordinal) >= 0;
                if (!ok) throw new Exception("wm_probe exit=" + p.ExitCode + " output=" + so.Replace("\r", " ").Replace("\n", " | "));
                string first = so.Split('\n')[0].Trim();
                return "exit=0 " + first + " file=" + Path.GetFileName(path);
            }
        }

        string VntLogTail()
        {
            try
            {
                string path = Path.Combine(vntDir, "vnt2-web.console.log");
                if (!File.Exists(path)) return "";
                string text = File.ReadAllText(path);
                string[] lines = text.Split(new char[] { '\n' }, StringSplitOptions.RemoveEmptyEntries);
                string tail = lines.Length > 0 ? lines[lines.Length - 1].Trim() : "";
                if (tail.Length > 160) tail = tail.Substring(0, 160);
                return tail;
            }
            catch { return ""; }
        }

        string FirstPid(string name)
        {
            try
            {
                Process[] ps = Process.GetProcessesByName(name);
                if (ps.Length == 0) return "";
                string s = ps[0].Id.ToString(CultureInfo.InvariantCulture);
                foreach (Process p in ps) { try { p.Dispose(); } catch { } }
                return s;
            }
            catch { return ""; }
        }

        string ActionGpuBurst(int seconds)
        {
            if (skipLoad || !File.Exists(targetCalibrate)) return "skipped";
            gpuBurstCount++;
            string outFile = Path.Combine(loadDir, "gpu_" + gpuBurstCount.ToString("D3") + ".jsonl");
            string args = string.Format(CultureInfo.InvariantCulture, "gpu --out \"{0}\" --seconds {1} --baseline 2 --vram-mib 128", outFile, seconds);
            StartBackgroundLoad("gpu_burst", targetCalibrate, args);
            return "spawned gpu burst seconds=" + seconds;
        }

        string ActionNetworkBurst(int seconds)
        {
            if (skipLoad) return "skipped";
            netBurstCount++;
            string args = string.Format(CultureInfo.InvariantCulture, "-s --limit-rate 2m --max-time {0} -o NUL \"https://speed.cloudflare.com/__down?bytes=100000000\"", seconds);
            StartBackgroundLoad("net_burst", "curl.exe", args);
            return "spawned network burst seconds=" + seconds;
        }

        void StartBackgroundLoad(string kind, string fileName, string args)
        {
            try
            {
                ProcessStartInfo psi = new ProcessStartInfo(fileName, args);
                psi.UseShellExecute = false;
                psi.CreateNoWindow = true;
                psi.WorkingDirectory = loadDir;
                psi.RedirectStandardOutput = true;
                psi.RedirectStandardError = true;
                Process p = Process.Start(psi);
                lock (loadProcesses) { loadProcesses.Add(p); }
                Thread t = new Thread(delegate()
                {
                    try
                    {
                        string so = p.StandardOutput.ReadToEnd();
                        string se = p.StandardError.ReadToEnd();
                        p.WaitForExit();
                        LogEvent("info", "load_" + kind, "background load finished", string.Format(CultureInfo.InvariantCulture,
                            "pid={0} exit={1} stdout={2} stderr={3}", p.Id, p.ExitCode, so.Replace("\r", " ").Replace("\n", " | "), se.Replace("\r", " ").Replace("\n", " | ")));
                    }
                    catch { }
                    finally
                    {
                        lock (loadProcesses) { loadProcesses.Remove(p); }
                        try { p.Dispose(); } catch { }
                    }
                });
                t.IsBackground = true;
                t.Start();
            }
            catch (Exception ex)
            {
                Warn("load_spawn", "failed to spawn " + kind, ex.Message);
            }
        }

        string ActionDiskBurst(int mb)
        {
            if (skipLoad) return "skipped";
            diskBurstCount++;
            int n = diskBurstCount;
            Thread t = new Thread(delegate()
            {
                try
                {
                    string path = Path.Combine(loadDir, "disk_burst_" + n.ToString("D3") + ".tmp");
                    byte[] buf = new byte[1024 * 1024];
                    new Random(n * 7919).NextBytes(buf);
                    Stopwatch s = Stopwatch.StartNew();
                    using (FileStream fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None, 1024 * 1024, FileOptions.SequentialScan))
                    {
                        for (int i = 0; i < mb; i++) fs.Write(buf, 0, buf.Length);
                        fs.Flush(true);
                    }
                    double writeSec = s.Elapsed.TotalSeconds;
                    s.Restart();
                    using (FileStream fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1024 * 1024, FileOptions.SequentialScan))
                    {
                        int total = 0, read;
                        while ((read = fs.Read(buf, 0, buf.Length)) > 0) total += read;
                    }
                    double readSec = s.Elapsed.TotalSeconds;
                    File.Delete(path);
                    LogEvent("info", "load_disk", "disk burst finished", string.Format(CultureInfo.InvariantCulture,
                        "mb={0} writeMBps={1:F1} readMBps={2:F1}", mb, mb / Math.Max(writeSec, 0.001), mb / Math.Max(readSec, 0.001)));
                }
                catch (Exception ex) { Warn("load_disk", "disk burst failed", ex.Message); }
            });
            t.IsBackground = true;
            t.Start();
            return "spawned disk burst mb=" + mb;
        }

        string ActionHourlyCheckpoint()
        {
            if (!ShowFlyout()) return "flyout unavailable";
            IntPtr f = FindFlyout();
            double lum; int colors;
            bool ok = CaptureFlyout("hourly_" + ((int)(sw.Elapsed.TotalSeconds / 3600)).ToString("D2") + "h", out lum, out colors);
            CloseFlyout();
            string bar = CaptureBarHash("taskbar_" + ((int)(sw.Elapsed.TotalSeconds / 3600)).ToString("D2") + "h");
            return "shot=" + ok + " lum=" + F(lum, 0) + " colors=" + colors + " barHash=" + bar;
        }

        // ---------------- schedules ----------------

        void UpdateLoadTargets(double t)
        {
            if (smokeMode || skipLoad)
            {
                cpuLoad.SetTarget(0);
                return;
            }
            double warmup = warmupSec;
            double end = durationSec - tailSec;
            if (t < warmup || t > end)
            {
                cpuLoad.SetTarget(0);
                return;
            }
            double pos = (t - warmup) % 600.0;
            int target = pos < 480.0 ? cpuBase : cpuBurst;
            cpuLoad.SetTarget(target);
            if (!memLoadStarted && t >= warmup)
            {
                memLoadStarted = true;
                memLoad.Start(memGb);
                LogEvent("info", "load_memory", "memory load started", "targetGB=" + F(memGb, 2));
            }
            if (memLoadStarted && t > end && memLoad.AllocatedGb > 0)
            {
                // Stop memory churn at the end; actual release happens in cleanup.
            }
        }

        void RunFull()
        {
            SetPhase("baseline");
            StartSampler();

            // Realistic heavy-usage soak: sustained CPU/memory/GPU/network/disk load,
            // with sparse, realistic user interactions only (no rapid UI hammering).
            double nextUiLook = 600;
            int lookIndex = 0;
            double nextProbe = 120;
            double nextGpu = 600;
            double nextNet = 480;
            double nextDisk = 720;
            double nextHourly = 3600;
            double nextSingle = 7200;
            double nextSensorKill = 15000;
            double nextSuspend = 16200;
            double nextExplorer = 23400;
            double nextVntRestart = -1;
            double nextVntConnect = 600;
            double vntReclaimCheckAt = -1;
            double vntIdleReconnectAt = -1;
            int vntIdleStage = 0;
            bool vntIdleDone = false;
            bool vntConnected = false;

            double[] pauseTimes = new double[] { 12600, 28800 };
            int pauseIndex = 0;
            double[] tempOffTimes = new double[] { 3600, 30000 };
            double[] tempOnTimes = new double[] { 3900, 30300 };
            int tempIndex = 0;
            bool tempOffPending = false;
            double[] settingTimes = new double[] { 7200, 14400, 18000, 21600, 25200, 28800, 32400, 34200, 37800 };
            string[] settingKinds = new string[] { "theme", "theme", "taskbar_mode", "taskbar_mode", "taskbar_mode", "interval", "interval", "history", "history" };
            int[] settingValues = new int[] { 1, 2, 1, 2, 0, 2000, 1000, 30, 60 };
            int settingIndex = 0;

            while (!stopRequested)
            {
                double t = sw.Elapsed.TotalSeconds;
                if (t >= durationSec) break;
                EnsureAppAlive();
                UpdateLoadTargets(t);
                if (t > durationSec - 20) { Thread.Sleep(200); continue; }

                // VNT initial connect
                if (vntTestProfileAvailable && !vntConnected && vntIdleStage == 0 && vntReconnectAt <= 0 && nextVntConnect > 0 && t >= nextVntConnect)
                {
                    nextVntConnect = -1;
                    if (RunAction("vnt_connect", delegate { return ActionVntConnect(); }))
                    {
                        vntConnected = true;
                        nextVntRestart = 6 * 3600;
                    }
                }

                // VNT reconnect after app crash recovery
                if (vntReconnectAt > 0 && t >= vntReconnectAt && vntIdleStage == 0)
                {
                    vntReconnectAt = -1;
                    if (RunAction("vnt_connect", delegate { return ActionVntConnect(); }))
                    {
                        vntConnected = true;
                        if (nextVntRestart <= 0) nextVntRestart = t + 3600;
                    }
                }

                // One realistic VNT idle-reclaim scenario at hour 3.
                if (!vntIdleDone && t >= 3 * 3600.0 && vntConnected && vntIdleStage == 0)
                {
                    vntIdleDone = true;
                    RunAction("vnt_disconnect_idle", delegate { return ActionVntDisconnect(); });
                    vntConnected = false;
                    vntIdleStage = 1;
                    vntReclaimCheckAt = t + 380;
                    vntIdleReconnectAt = t + 420;
                    vntShouldBeConnected = false;
                }
                if (vntIdleStage == 1 && t >= vntReclaimCheckAt)
                {
                    int vc = CountProcess("vnt2_web");
                    if (vc == 0)
                    {
                        LogEvent("info", "vnt_idle_reclaim", "vnt2_web reclaimed after idle timeout", "elapsed=" + F(t - (vntIdleReconnectAt - 420), 1) + "s");
                    }
                    else
                    {
                        Warn("vnt_idle_reclaim", "vnt2_web still running after idle timeout window", "count=" + vc);
                    }
                    vntIdleStage = 2;
                }
                if (vntIdleStage == 2 && t >= vntIdleReconnectAt)
                {
                    vntIdleStage = 0;
                    if (vntTestProfileAvailable)
                    {
                        if (RunAction("vnt_connect", delegate { return ActionVntConnect(); }))
                        {
                            vntConnected = true;
                            nextVntRestart = 6 * 3600;
                        }
                    }
                }
                if (vntConnected && vntIdleStage == 0 && nextVntRestart > 0 && t >= nextVntRestart)
                {
                    nextVntRestart = -1;
                    RunAction("vnt_restart", delegate { return ActionVntRestart(); });
                }

                // Sparse realistic UI looks: every 30 minutes open the panel briefly;
                // every other look visits one detail page.
                if (t >= nextUiLook)
                {
                    nextUiLook = t + 1800;
                    lookIndex++;
                    int variant = 0;
                    if (vntIdleStage == 0 && (lookIndex % 2 == 1))
                    {
                        variant = ((lookIndex / 2) % 5) + 1; // CPU / Memory / GPU / Network / VNT
                    }
                    bool capture = lookIndex <= 2 || (t % 3600.0) < 900;
                    int v = variant;
                    bool c = capture;
                    RunAction("ui_look", delegate { return ActionUiLook(v, c); });
                }

                // Settings changes are rare, realistic, and persist for a while.
                if (settingIndex < settingTimes.Length && t >= settingTimes[settingIndex])
                {
                    string kind = settingKinds[settingIndex];
                    int value = settingValues[settingIndex];
                    settingIndex++;
                    RunAction("change_setting_" + kind, delegate { return ActionChangeSetting(kind, value); });
                }

                // Manual pause for 30 s, twice in 12 h.
                if (pauseIndex < pauseTimes.Length && t >= pauseTimes[pauseIndex])
                {
                    pauseIndex++;
                    RunAction("pause_hold_30s", delegate { return ActionPauseHold(30); });
                }

                // Temperature monitor off/on twice in 12 h.
                if (!tempOffPending && tempIndex < tempOffTimes.Length && t >= tempOffTimes[tempIndex])
                {
                    tempOffPending = true;
                    RunAction("temperature_toggle_off", delegate { return ActionTemperatureToggle(); });
                }
                if (tempOffPending && tempIndex < tempOnTimes.Length && t >= tempOnTimes[tempIndex])
                {
                    tempOffPending = false;
                    tempIndex++;
                    RunAction("temperature_toggle_on", delegate { return ActionTemperatureToggle(); });
                }

                if (t >= nextSingle)
                {
                    nextSingle = double.MaxValue;
                    RunAction("single_instance", delegate { return ActionSingleInstance(); });
                }
                if (t >= nextSuspend)
                {
                    nextSuspend = double.MaxValue;
                    RunAction("suspend_resume", delegate { return ActionSuspendResume(); });
                }
                if (t >= nextSensorKill)
                {
                    nextSensorKill = double.MaxValue;
                    if (ReadRegDword("TemperatureEnabled", 0) != 0)
                    {
                        RunAction("sensor_host_kill", delegate { return ActionSensorKill(); });
                    }
                }
                if (t >= nextExplorer)
                {
                    nextExplorer = double.MaxValue;
                    RunAction("explorer_restart", delegate { return ActionExplorerRestart(); });
                }
                if (t >= nextProbe)
                {
                    nextProbe = t + 3600;
                    RunAction("probe", delegate { return ActionProbe(); });
                }
                if (t >= nextGpu)
                {
                    nextGpu = t + 900;
                    RunAction("gpu_burst", delegate { return ActionGpuBurst(60); });
                }
                if (t >= nextNet)
                {
                    nextNet = t + 600;
                    RunAction("network_burst", delegate { return ActionNetworkBurst(20); });
                }
                if (t >= nextDisk)
                {
                    nextDisk = t + 900;
                    RunAction("disk_burst", delegate { return ActionDiskBurst(128); });
                }
                if (t >= nextHourly)
                {
                    nextHourly = t + 3600;
                    RunAction("hourly_checkpoint", delegate { return ActionHourlyCheckpoint(); });
                }

                Thread.Sleep(200);
            }
        }

        void RunSmoke()
        {
            SetPhase("smoke");
            StartSampler();
            Thread.Sleep(5000);
            RunAction("probe", delegate { return ActionProbe(); });
            RunAction("ui_tour", delegate { return ActionUiTour(true); });
            RunAction("settings_sweep", delegate { return ActionSettingsSweep(true); });
            RunAction("pause_resume", delegate { return ActionPauseResume(true); });
            RunAction("rapid_interactions", delegate { return ActionRapidFlyout(); });
            RunAction("single_instance", delegate { return ActionSingleInstance(); });
            RunAction("suspend_resume", delegate { return ActionSuspendResume(); });
            RunAction("temperature_toggle_off", delegate { return ActionTemperatureToggle(); });
            RunAction("temperature_toggle_on", delegate { return ActionTemperatureToggle(); });
            RunAction("vnt_connect", delegate { return ActionVntConnect(); });
            RunAction("vnt_restart", delegate { return ActionVntRestart(); });
            RunAction("vnt_disconnect", delegate { return ActionVntDisconnect(); });
            RunAction("sensor_host_kill", delegate { return ActionSensorKill(); });
            // Loads
            SetPhase("smoke-load");
            if (!skipLoad)
            {
                cpuLoad.SetTarget(50);
                memLoad.Start(Math.Min(0.5, memGb));
                RunAction("gpu_burst", delegate { return ActionGpuBurst(2); });
                RunAction("network_burst", delegate { return ActionNetworkBurst(5); });
                RunAction("disk_burst", delegate { return ActionDiskBurst(32); });
                Thread.Sleep(6000);
                RunAction("ui_tour_under_load", delegate { return ActionUiTour(false); });
                cpuLoad.SetTarget(0);
                Thread.Sleep(2000);
            }
            RunAction("taskbar_toggle_restart", delegate { return ActionTaskbarBarToggleOffAndRestart(); });
            RunAction("explorer_restart", delegate { return ActionExplorerRestart(); });
            RunAction("app_clean_restart", delegate { StopApp("smoke-restart"); Thread.Sleep(1000); LaunchApp("smoke-restart"); return "clean restart"; });
            RunAction("probe_after", delegate { return ActionProbe(); });
            RunAction("final_checkpoint", delegate { return ActionHourlyCheckpoint(); });
            Thread.Sleep(2000);
        }

        void FinishCleanup()
        {
            try { stopRequested = true; } catch { }
            try { cpuLoad.Stop(); } catch { }
            try { memLoad.Stop(); } catch { }
            StopSampler();
            try
            {
                lock (loadProcesses)
                {
                    foreach (Process p in loadProcesses.ToArray())
                    {
                        try { if (!p.HasExited) p.Kill(); } catch { }
                    }
                    loadProcesses.Clear();
                }
            }
            catch { }
            try { StopApp("harness-end"); } catch { }
            // Make sure no test-created helper remains.
            if (CountProcess("WindowsMonitor.SensorHost") > 0 || CountProcess("vnt2_web") > 0)
            {
                Fail("orphan_process", "helper process remained after final stop", "sensor=" + CountProcess("WindowsMonitor.SensorHost") + " vnt=" + CountProcess("vnt2_web"));
                KillProcessesByName("WindowsMonitor.SensorHost");
                KillProcessesByName("vnt2_web");
            }
            try { RestoreSettings(); } catch (Exception ex) { Warn("settings_restore", "restore failed", ex.Message); }
            try { RestoreVnt(); } catch (Exception ex) { Warn("vnt_restore", "restore failed", ex.Message); }
            CheckNewCrashDumps();
        }

        void RunReportScript()
        {
            if (string.IsNullOrEmpty(reportScript) || !File.Exists(reportScript)) return;
            try
            {
                string pwsh = "pwsh";
                string pf = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "PowerShell", "7", "pwsh.exe");
                if (File.Exists(pf)) pwsh = pf;
                ProcessStartInfo psi = new ProcessStartInfo(pwsh, string.Format(CultureInfo.InvariantCulture,
                    "-NoProfile -ExecutionPolicy Bypass -File \"{0}\" -RunDir \"{1}\"", reportScript, runDir));
                psi.UseShellExecute = false;
                psi.CreateNoWindow = true;
                psi.RedirectStandardOutput = true;
                psi.RedirectStandardError = true;
                using (Process p = Process.Start(psi))
                {
                    string so = p.StandardOutput.ReadToEnd();
                    string se = p.StandardError.ReadToEnd();
                    bool ok = p.WaitForExit(180000);
                    if (!ok) { try { p.Kill(); } catch { } }
                    string line = string.Format(CultureInfo.InvariantCulture, "[{0}] REPORT {1}: exit={2} stdout={3} stderr={4}",
                        NowIso(), (ok && p.ExitCode == 0) ? "ok" : "failed", ok ? p.ExitCode.ToString(CultureInfo.InvariantCulture) : "timeout",
                        so.Replace("\r", " ").Replace("\n", " | "), se.Replace("\r", " ").Replace("\n", " | "));
                    try { File.AppendAllText(Path.Combine(runDir, "harness.log"), line + Environment.NewLine, new UTF8Encoding(false)); } catch { }
                    try { Console.WriteLine(line); } catch { }
                }
            }
            catch (Exception ex)
            {
                string line = string.Format(CultureInfo.InvariantCulture, "[{0}] REPORT failed: {1}", NowIso(), ex.Message);
                try { File.AppendAllText(Path.Combine(runDir, "harness.log"), line + Environment.NewLine, new UTF8Encoding(false)); } catch { }
            }
        }

        void WriteSummary(bool completed)
        {
            string path = Path.Combine(runDir, "summary.json");
            StringBuilder sb = new StringBuilder();
            sb.Append("{\n");
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"completed\": {0},\n", completed ? "true" : "false");
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"mode\": \"{0}\",\n", smokeMode ? "smoke" : "full");
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"duration_planned_s\": {0},\n", durationSec);
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"duration_actual_s\": {0},\n", F(sw.Elapsed.TotalSeconds, 2));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"started\": \"{0}\",\n", Esc(runStartIso));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"samples\": {0},\n", sampleCount);
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"failures\": {0},\n", failCount);
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"warnings\": {0},\n", warnCount);
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"crashes\": {0},\n", crashCount);
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"app_restarts\": {0},\n", appRestarts);
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"recoveries\": {0},\n", recoveryCount);
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"max_wm_private_mb\": {0},\n", F(maxWmPriv, 2));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"max_wm_working_set_mb\": {0},\n", F(maxWmWs, 2));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"max_wm_handles\": {0},\n", F(maxWmHandles, 0));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"max_wm_gdi\": {0},\n", F(maxWmGdi, 0));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"max_wm_user\": {0},\n", F(maxWmUser, 0));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"max_ui_latency_ms\": {0},\n", F(maxUiMs, 1));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"max_sensor_private_mb\": {0},\n", F(maxSensorPriv, 2));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"max_vnt_working_set_mb\": {0},\n", F(maxVntWs, 2));
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"crash_dump_count\": {0},\n", CrashDumpCount());
            sb.AppendFormat(CultureInfo.InvariantCulture, "  \"wer_events\": \"{0}\",\n", Esc(QueryWerEvents()));
            sb.Append("  \"failure_list\": [");
            for (int i = 0; i < failureList.Count; i++)
            {
                if (i > 0) sb.Append(", ");
                sb.Append("\"").Append(Esc(failureList[i])).Append("\"");
            }
            sb.Append("],\n  \"warning_list\": [");
            for (int i = 0; i < warningList.Count; i++)
            {
                if (i > 0) sb.Append(", ");
                sb.Append("\"").Append(Esc(warningList[i])).Append("\"");
            }
            sb.Append("]\n}\n");
            File.WriteAllText(path, sb.ToString(), new UTF8Encoding(false));
            lock (logLock)
            {
                WriteLineLocked(logWriter, "summary written: " + path);
            }
        }
    }

    static class Program
    {
        static string Arg(string[] args, string name, string def)
        {
            for (int i = 0; i < args.Length - 1; i++)
            {
                if (args[i] == name) return args[i + 1];
            }
            return def;
        }

        static bool Flag(string[] args, string name)
        {
            for (int i = 0; i < args.Length; i++) if (args[i] == name) return true;
            return false;
        }

        static int Main(string[] args)
        {
            try
            {
                Native.SetProcessDPIAware();
                string exe = Arg(args, "--exe", @"release\0.6.0\WindowsMonitor-0.6.0-win-x64.exe");
                string probe = Arg(args, "--probe", @"out\build\ninja-release\bin\wm_probe.exe");
                string calibrate = Arg(args, "--calibrate", @"out\build\ninja-release\bin\wm_calibrate.exe");
                string outDir = Arg(args, "--out", @"out\soak\run-" + DateTime.Now.ToString("yyyyMMdd-HHmmss"));
                int duration = int.Parse(Arg(args, "--duration", "43200"), CultureInfo.InvariantCulture);
                int sampleMs = int.Parse(Arg(args, "--sample-ms", "2000"), CultureInfo.InvariantCulture);
                double memGb = double.Parse(Arg(args, "--mem-gb", "4"), CultureInfo.InvariantCulture);
                int cpuBase = int.Parse(Arg(args, "--cpu-base", "60"), CultureInfo.InvariantCulture);
                int cpuBurst = int.Parse(Arg(args, "--cpu-burst", "80"), CultureInfo.InvariantCulture);
                bool smoke = Flag(args, "--smoke");
                bool skipLoad = Flag(args, "--skip-load");
                double warmup = double.Parse(Arg(args, "--warmup-seconds", "300"), CultureInfo.InvariantCulture);
                double tail = double.Parse(Arg(args, "--tail-seconds", "180"), CultureInfo.InvariantCulture);
                string reportScript = Arg(args, "--report-script", "");
                SoakRunner runner = new SoakRunner(exe, probe, calibrate, outDir, duration, sampleMs, memGb, cpuBase, cpuBurst, smoke, skipLoad, warmup, tail, reportScript);
                return runner.Run();
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("fatal: " + ex);
                return 1;
            }
        }
    }
}
