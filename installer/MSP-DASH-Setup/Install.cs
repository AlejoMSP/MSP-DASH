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

        // The elevated side: copy this exe into Program Files.
        public static int RunInstallMode()
        {
            try
            {
                Directory.CreateDirectory(Dir);
                if (IsInstalledCopy) return 0;
                var old = InstalledExe + ".old";
                for (int i = 0; i < 20; i++)
                {
                    try
                    {
                        if (File.Exists(old)) File.Delete(old);
                        if (File.Exists(InstalledExe)) File.Move(InstalledExe, old);
                        File.Copy(Me, InstalledExe, true);
                        return 0;
                    }
                    catch (IOException) { Thread.Sleep(250); }   // the old one is still closing
                }
                return 2;
            }
            catch { return 1; }
        }
        public static void CleanOld() { try { var o = InstalledExe + ".old"; if (File.Exists(o)) File.Delete(o); } catch { } }   // only works elevated; harmless otherwise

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
                if (r != 0) return r == -1 ? "Windows' permission prompt was closed, so the app was not copied to Program Files." : "Copying to Program Files failed (code " + r + ").";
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
