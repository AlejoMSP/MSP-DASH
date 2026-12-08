// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Setup.cs - the work behind the window: finding tools, running installs, writing this PC's settings. Every step
// does what install.ps1 and tools\setup-pc.ps1 do, so the window and the scripts never disagree.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;

namespace MspDashSetup
{
    public static class Setup
    {
        public const string RepoUrl = "https://github.com/AlejoMSP/MSP-DASH.git";
        public const string RepoWeb = "https://github.com/AlejoMSP/MSP-DASH";

        // PATH as Windows has it now (an install in this session changes it; this process still has the old one)
        public static void RefreshPath()
        {
            var m = Environment.GetEnvironmentVariable("Path", EnvironmentVariableTarget.Machine) ?? "";
            var u = Environment.GetEnvironmentVariable("Path", EnvironmentVariableTarget.User) ?? "";
            Environment.SetEnvironmentVariable("Path", m.TrimEnd(';') + ";" + u);
        }

        public static string FindExe(string name, params string[] extraDirs)
        {
            RefreshPath();
            var dirs = (Environment.GetEnvironmentVariable("Path") ?? "").Split(';').Concat(extraDirs);
            foreach (var d in dirs)
            {
                if (string.IsNullOrWhiteSpace(d)) continue;
                try { var p = Path.Combine(Environment.ExpandEnvironmentVariables(d.Trim()), name); if (File.Exists(p)) return p; }
                catch { }
            }
            return null;
        }
        public static string Git() => FindExe("git.exe", @"%ProgramFiles%\Git\cmd", @"%LOCALAPPDATA%\Programs\Git\cmd");
        public static string CodeBin()
        {
            foreach (var d in new[] { @"%LOCALAPPDATA%\Programs\Microsoft VS Code\bin", @"%ProgramFiles%\Microsoft VS Code\bin", @"%ProgramFiles(x86)%\Microsoft VS Code\bin" })
            {
                var x = Environment.ExpandEnvironmentVariables(d);
                if (File.Exists(Path.Combine(x, "code.cmd"))) return x;
            }
            return null;
        }
        public static string ArduinoCli() => FindExe("arduino-cli.exe", @"%ProgramFiles%\Arduino CLI", @"%LOCALAPPDATA%\Microsoft\WinGet\Links");
        public static bool RepoLibsThere(string repo) => Directory.Exists(Path.Combine(repo, @".arduino\libraries\lvgl"));

        // Run a program; each output line goes to onLine. Returns its exit code.
        public static Task<int> Run(string file, string args, string cwd, Action<string> onLine)
        {
            var tcs = new TaskCompletionSource<int>();
            var psi = new ProcessStartInfo(file, args)
            {
                WorkingDirectory = cwd ?? Environment.CurrentDirectory,
                UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardOutput = true, RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8,
            };
            var p = new Process { StartInfo = psi, EnableRaisingEvents = true };
            p.OutputDataReceived += (s, e) => { if (e.Data != null) onLine(e.Data); };
            p.ErrorDataReceived += (s, e) => { if (e.Data != null) onLine(e.Data); };
            p.Exited += (s, e) => { p.WaitForExit(); tcs.TrySetResult(p.ExitCode); p.Dispose(); };
            try { p.Start(); p.BeginOutputReadLine(); p.BeginErrorReadLine(); }
            catch (Exception ex) { onLine("Could not start " + file + ": " + ex.Message); tcs.TrySetResult(-1); }
            return tcs.Task;
        }

        public static Task<int> Winget(string id, Action<string> onLine) =>
            Run("winget", "install --id " + id + " --exact --silent --accept-package-agreements --accept-source-agreements --disable-interactivity", null, onLine);
        public static bool HasWinget() => FindExe("winget.exe", @"%LOCALAPPDATA%\Microsoft\WindowsApps") != null;

        // Put a folder on the user's PATH for good (and in this process)
        public static void AddUserPath(string dir)
        {
            var u = Environment.GetEnvironmentVariable("Path", EnvironmentVariableTarget.User) ?? "";
            if (!u.Split(';').Any(x => string.Equals(x.Trim().TrimEnd('\\'), dir.TrimEnd('\\'), StringComparison.OrdinalIgnoreCase)))
                Environment.SetEnvironmentVariable("Path", (u.Length > 0 ? u.TrimEnd(';') + ";" : "") + dir, EnvironmentVariableTarget.User);
            RefreshPath();
        }

        // ---- where the project is on this PC (for MSP-DASH Flash): %APPDATA%\MSP-DASH\repo.txt ----
        static string SettingsDir => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "MSP-DASH");
        public static void SaveRepo(string repo) { Directory.CreateDirectory(SettingsDir); File.WriteAllText(Path.Combine(SettingsDir, "repo.txt"), repo); }
        public static string SavedRepo() { try { var r = File.ReadAllText(Path.Combine(SettingsDir, "repo.txt")).Trim(); return r.Length > 0 ? r : null; } catch { return null; } }
        // A copy of this program in %LOCALAPPDATA%\MSP-DASH and a desktop shortcut "MSP-DASH Flash" (opens the Flash page)
        public static void MakeFlashShortcut()
        {
            var dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MSP-DASH");
            Directory.CreateDirectory(dir);
            var me = Process.GetCurrentProcess().MainModule.FileName;
            var copy = Path.Combine(dir, "MSP-DASH-Setup.exe");
            if (!string.Equals(me, copy, StringComparison.OrdinalIgnoreCase)) File.Copy(me, copy, true);
            var lnkPath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "MSP-DASH Flash.lnk");
            var t = Type.GetTypeFromProgID("WScript.Shell");
            var shell = Activator.CreateInstance(t);
            var lnk = t.InvokeMember("CreateShortcut", System.Reflection.BindingFlags.InvokeMethod, null, shell, new object[] { lnkPath });
            var lt = lnk.GetType();
            lt.InvokeMember("TargetPath", System.Reflection.BindingFlags.SetProperty, null, lnk, new object[] { copy });
            lt.InvokeMember("Arguments", System.Reflection.BindingFlags.SetProperty, null, lnk, new object[] { "-Flash" });
            lt.InvokeMember("IconLocation", System.Reflection.BindingFlags.SetProperty, null, lnk, new object[] { copy + ",0" });
            lt.InvokeMember("Description", System.Reflection.BindingFlags.SetProperty, null, lnk, new object[] { "Flash an MSP-DASH board" });
            lt.InvokeMember("Save", System.Reflection.BindingFlags.InvokeMethod, null, lnk, null);
        }

        // ---- this PC's hardware list: msp-dash.local.json in the repo (git-ignored), read by the build scripts ----
        public class Hardware { public bool S143 = true, S175; public string Gauge = "none"; }
        public static string HardwarePath(string repo) => Path.Combine(repo, "msp-dash.local.json");
        public static Hardware LoadHardware(string repo)
        {
            var h = new Hardware();
            try
            {
                var t = File.ReadAllText(HardwarePath(repo));
                var sc = Regex.Match(t, "\"screens\"\\s*:\\s*\\[([^\\]]*)\\]");
                if (sc.Success) { h.S143 = sc.Groups[1].Value.Contains("\"1.43\""); h.S175 = sc.Groups[1].Value.Contains("\"1.75\""); }
                var g = Regex.Match(t, "\"gauge\"\\s*:\\s*\"(none|s3|zero|devkitc)\"");
                if (g.Success) h.Gauge = g.Groups[1].Value;
            }
            catch { }
            return h;
        }
        public static void SaveHardware(string repo, Hardware h)
        {
            var s = new List<string>();
            if (h.S143) s.Add("\"1.43\"");
            if (h.S175) s.Add("\"1.75\"");
            var json = "{\n  \"screens\": [" + string.Join(", ", s) + "],\n  \"hub\": \"esp32-devkitc\",\n  \"gauge\": \"" + h.Gauge + "\"\n}\n";
            File.WriteAllText(HardwarePath(repo), json, new UTF8Encoding(false));
        }

        // ---- wifi_config.h: from each folder's wifi_config.h.example, with the values filled in ----
        public static readonly string[] WifiFolders = { "esp32-input", "esp32s3-amoled-bsp-base" };
        public static bool WifiSet(string repo) => WifiFolders.All(f => File.Exists(Path.Combine(repo, f, "wifi_config.h")));
        public static string CString(string v) => (v ?? "").Replace("\\", "\\\\").Replace("\"", "\\\"");
        public static string FillWifi(string example, string ssid, string pass, string ota)
        {
            string Put(string text, string key, string val) =>
                Regex.Replace(text, "^(#define\\s+" + key + "\\s+)\"[^\"\\n]*\"", m => m.Groups[1].Value + "\"" + CString(val) + "\"", RegexOptions.Multiline);
            return Put(Put(Put(example, "WIFI_SSID", ssid), "WIFI_PASSWORD", pass), "OTA_PASSWORD", ota);
        }
        public static void WriteWifi(string repo, string ssid, string pass, string ota)
        {
            foreach (var f in WifiFolders)
            {
                var ex = Path.Combine(repo, f, "wifi_config.h.example");
                File.WriteAllText(Path.Combine(repo, f, "wifi_config.h"), FillWifi(File.ReadAllText(ex), ssid, pass, ota), new UTF8Encoding(false));
            }
        }
    }
}
