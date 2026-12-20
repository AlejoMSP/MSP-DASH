// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// App.xaml.cs - where the program starts (1a):
//   -install       (run elevated by Install.Elevate) copy this exe to Program Files\MSP-DASH and quit
//   a copy that is not the installed one: after the first setup, put it in place of the installed one when it is a
//                  different version, then open the installed one (no setup again); before it, the setup wizard
//   the installed copy: the app (AppWindow), or the wizard while setup was never finished, or -Flash: the Flash page
// WebView2's managed DLLs are packed into this exe: AssemblyResolve below hands them to .NET from the resources.
using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows;

namespace MspDashSetup
{
    public partial class App : Application
    {
        static App() { AppDomain.CurrentDomain.AssemblyResolve += ResolveEmbedded; }

        static Assembly ResolveEmbedded(object sender, ResolveEventArgs args)
        {
            var name = new AssemblyName(args.Name).Name + ".dll";
            using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream("wv2." + name))
            {
                if (s == null) return null;
                var b = new byte[s.Length]; int n = 0; while (n < b.Length) n += s.Read(b, n, b.Length - n);
                return Assembly.Load(b);
            }
        }

        static bool Has(string[] a, string flag) => a.Any(x => x.Equals(flag, StringComparison.OrdinalIgnoreCase));
        static string After(string[] a, string flag) { int i = Array.FindIndex(a, x => x.Equals(flag, StringComparison.OrdinalIgnoreCase)); return i >= 0 && i + 1 < a.Length ? a[i + 1] : null; }

        void OnStartup(object sender, StartupEventArgs e)
        {
            var args = e.Args ?? new string[0];
            if (Has(args, "-install")) { Shutdown(Install.RunInstallMode()); return; }
            ShutdownMode = ShutdownMode.OnLastWindowClose;
            var st = AppState.Load();

            if (!Install.IsInstalledCopy)
            {
                if (st.SetupDone && File.Exists(Install.InstalledExe))
                {
                    // A downloaded exe after the first setup: no setup again. A different version replaces the installed one.
                    var installed = Install.VersionOf(Install.InstalledExe);
                    string from = null;
                    if (installed != Install.MyTag)
                    {
                        if (Install.Elevate(Install.Me) == 0) from = installed;
                        else MessageBox.Show("Windows did not let it replace the installed MSP-DASH (" + installed + "), so that one opens instead.", "MSP-DASH");
                    }
                    var pass = string.Join(" ", args.Select(a => "\"" + a + "\""));
                    if (from != null) { st.UpdatedFrom = from; st.Save(); }
                    Process.Start(new ProcessStartInfo(Install.InstalledExe, pass) { UseShellExecute = false });
                    Shutdown(0);
                    return;
                }
                new MainWindow().Show();   // first time on this PC: the setup wizard (it installs the app at the end)
                return;
            }

            Install.CleanOld();
            if (!st.SetupDone) { new MainWindow().Show(); return; }
            if (Has(args, "-Flash")) { var w = new MainWindow(); w.OpenFlash(); w.Show(); return; }
            if (After(args, "-updated") is string u) { st.UpdatedFrom = u; st.Save(); }
            new AppWindow().Show();
        }
    }
}
