// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Install.cs - the app lives in C:\Program Files\MSP-DASH\MSP-DASH.exe (1a). Writing there needs administrator rights,
// so this exe is run once more with "-install" through Windows' permission prompt (Elevate), copies itself there and
// quits; the app itself never runs as administrator. A running exe cannot be overwritten but can be renamed, so the
// old one becomes MSP-DASH.exe.old (deleted by the next install, which runs elevated).
using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Management;
using System.Reflection;
using System.Threading;

namespace MspDashSetup
{
    public static class Install
    {
        public static string Dir => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "MSP-DASH");
        public static string InstalledExe => Path.Combine(Dir, "MSP-DASH.exe");
        public static string Me => Process.GetCurrentProcess().MainModule.FileName;
        public static bool IsInstalledCopy => string.Equals(Path.GetFullPath(Me), Path.GetFullPath(InstalledExe), StringComparison.OrdinalIgnoreCase);
        public static string MyTag => Assembly.GetExecutingAssembly().GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion?.Split('+')[0] ?? "dev";
        // When this exe was built (UTC), from the csproj; null for an exe from before app 1a.6
        public static DateTime? MyBuildTime
        {
            get
            {
                var v = Assembly.GetExecutingAssembly().GetCustomAttributes<AssemblyMetadataAttribute>().FirstOrDefault(a => a.Key == "BuildTime")?.Value;
                return DateTime.TryParse(v, System.Globalization.CultureInfo.InvariantCulture, System.Globalization.DateTimeStyles.AdjustToUniversal | System.Globalization.DateTimeStyles.AssumeUniversal, out var t) ? t : (DateTime?)null;
            }
        }
        public static string VersionOf(string exe)
        {
            try { return (FileVersionInfo.GetVersionInfo(exe).ProductVersion ?? "").Split('+')[0]; } catch { return ""; }
        }
        // "2026-12-20" -> "v2026-12-20"; "test.42" -> "test build 42"; "dev" -> "dev build"
        public static string Pretty(string tag) =>
            tag == null || tag == "" || tag == "dev" ? "dev build" : tag.StartsWith("test.") ? "test build " + tag.Substring(5) :
            tag.StartsWith("nightly.") ? "nightly " + tag.Substring(8) : "v" + tag;

        // Runs exe -install with the Windows permission prompt; 0 = installed. -1: the prompt was refused or it failed.
        public static int Elevate(string exe)
        {
            try
            {
                using (var p = Process.Start(new ProcessStartInfo(exe, "-install") { UseShellExecute = true, Verb = "runas" }))
                { p.WaitForExit(); return p.ExitCode; }
            }
            catch { return -1; }
        }

        // The elevated side: copy this exe into Program Files. 0 = done; 1 = an error (written to install.log); 2 = still locked.
        // Old copies that are still running (a stale MSP-DASH.exe.old) are closed; a locked .old gets a new name instead.
        public static string LogPath => Path.Combine(Dir, "install.log");
        public static int RunInstallMode()
        {
            try
            {
                Directory.CreateDirectory(Dir);
                if (IsInstalledCopy) return 0;
                Log("install " + MyTag + " from " + Me);
                KillStale();
                foreach (var o in Directory.GetFiles(Dir, "MSP-DASH.exe.old*")) { try { File.Delete(o); } catch (Exception ex) { Log("could not delete " + Path.GetFileName(o) + ": " + ex.Message); } }
                Exception last = null;
                for (int i = 0; i < 40; i++)
                {
                    try
                    {
                        if (File.Exists(InstalledExe))
                        {
                            var old = InstalledExe + ".old";
                            if (File.Exists(old)) old = InstalledExe + ".old" + DateTime.Now.Ticks;   // a locked .old: leave it, the next install deletes it
                            File.SetAttributes(InstalledExe, FileAttributes.Normal);
                            File.Move(InstalledExe, old);
                        }
                        File.Copy(Me, InstalledExe, true);
                        Log("done");
                        return 0;
                    }
                    catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException) { last = ex; Thread.Sleep(250); }   // the old one is still closing
                }
                Log("failed: " + last?.GetType().Name + ": " + last?.Message);
                return 2;
            }
            catch (Exception ex) { Log("failed: " + ex.GetType().Name + ": " + ex.Message); return 1; }
        }
        // Other MSP-DASH processes running from Program Files (an old copy or a second window): they lock the files
        static void KillStale()
        {
            int me = Process.GetCurrentProcess().Id;
            foreach (var p in Process.GetProcessesByName("MSP-DASH"))
            {
                try
                {
                    if (p.Id == me) continue;
                    var path = p.MainModule.FileName;
                    if (!path.StartsWith(Dir, StringComparison.OrdinalIgnoreCase) || path.Equals(InstalledExe, StringComparison.OrdinalIgnoreCase) && !p.HasExited && IsCaller(p)) continue;
                    Log("closing " + Path.GetFileName(path) + " (pid " + p.Id + ")");
                    p.Kill(); p.WaitForExit(5000);
                }
                catch (Exception ex) { Log("could not close pid " + p.Id + ": " + ex.Message); }
                finally { p.Dispose(); }
            }
        }
        // The app that asked for this install (its update button) waits for it: never close that one
        static bool IsCaller(Process p)
        {
            try
            {
                using (var q = new ManagementObjectSearcher("SELECT ParentProcessId FROM Win32_Process WHERE ProcessId=" + Process.GetCurrentProcess().Id))
                    foreach (ManagementObject o in q.Get()) return Convert.ToInt32(o["ParentProcessId"]) == p.Id;
            }
            catch { }
            return true;   // unknown: keep it
        }
        static void Log(string line) { try { File.AppendAllText(LogPath, DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss") + "  " + line + Environment.NewLine); } catch { } }
        // What went wrong, for a message box: the code and the log's last line
        public static string WhyNot(int code)
        {
            if (code == -1) return "Windows' permission prompt was closed, so nothing was installed.";
            string last = null;
            try { last = File.ReadAllLines(LogPath).LastOrDefault(l => l.Contains("failed") || l.Contains("could not")); } catch { }
            return "Installing failed (code " + code + ")." + (last != null ? "\n\n" + last.Substring(Math.Min(20, last.Length)).Trim() : "") + "\n\nLog: " + LogPath;
        }
        public static void CleanOld() { }   // kept for the old callers: RunInstallMode cleans up (it runs elevated)

        // "MSP-DASH" on the desktop and in the Start menu; the old "MSP-DASH Flash" shortcut now opens the installed app's Flash page
        public static void MakeShortcuts()
        {
            Shortcut(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "MSP-DASH.lnk"), "", "MSP-DASH: boards, backups, live gauges, flashing");
            var start = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Programs), "MSP-DASH.lnk");
            Shortcut(start, "", "MSP-DASH");
            var flash = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "MSP-DASH Flash.lnk");
            if (File.Exists(flash)) Shortcut(flash, "-Flash", "Flash an MSP-DASH board");
        }
        static void Shortcut(string lnkPath, string args, string desc)
        {
            var t = Type.GetTypeFromProgID("WScript.Shell");
            var shell = Activator.CreateInstance(t);
            var lnk = t.InvokeMember("CreateShortcut", BindingFlags.InvokeMethod, null, shell, new object[] { lnkPath });
            var lt = lnk.GetType();
            lt.InvokeMember("TargetPath", BindingFlags.SetProperty, null, lnk, new object[] { InstalledExe });
            lt.InvokeMember("Arguments", BindingFlags.SetProperty, null, lnk, new object[] { args });
            lt.InvokeMember("IconLocation", BindingFlags.SetProperty, null, lnk, new object[] { InstalledExe + ",0" });
            lt.InvokeMember("Description", BindingFlags.SetProperty, null, lnk, new object[] { desc });
            lt.InvokeMember("Save", BindingFlags.InvokeMethod, null, lnk, null);
        }

        // At the end of the setup wizard (or "Install the app only"): copy to Program Files, shortcuts, setup done.
        // Returns null when it worked, else what went wrong.
        public static string Finish(string homeSsid)
        {
            if (!IsInstalledCopy)
            {
                int r = Elevate(Me);
                if (r != 0) return Install.WhyNot(r);
            }
            try { MakeShortcuts(); } catch { }
            var st = AppState.Load();
            st.SetupDone = true;
            if (!string.IsNullOrWhiteSpace(homeSsid)) st.HomeSsid = homeSsid.Trim();
            st.Save();
            return null;
        }
    }
}
