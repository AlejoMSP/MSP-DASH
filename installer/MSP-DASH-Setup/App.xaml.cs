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
                    // A downloaded exe after the first setup: no setup again. A different version replaces the installed one;
                    // when that one is open, ask first, close it, then replace it (1a.3).
                    var installed = Install.VersionOf(Install.InstalledExe);
                    bool running = SingleInstance.OtherRunning();
                    string from = null;
                    if (installed != Install.MyTag)
                    {
                        if (running)
                        {
                            var ans = MessageBox.Show("MSP-DASH " + Install.Pretty(installed) + " is open.\n\nUpdate it to " + Install.Pretty(Install.MyTag) +
                                "? It closes, updates and opens again.", "MSP-DASH", MessageBoxButton.YesNo, MessageBoxImage.Question);
                            if (ans != MessageBoxResult.Yes) { SingleInstance.SignalShow(); Shutdown(0); return; }
                            if (!SingleInstance.AskQuitAndWait(20000))
                            {
                                MessageBox.Show("The open MSP-DASH did not close, so nothing was updated. Close it, then open this file again.", "MSP-DASH");
                                SingleInstance.SignalShow(); Shutdown(0); return;
                            }
                        }
                        int r = Install.Elevate(Install.Me);
                        if (r == 0) from = installed;
                        else MessageBox.Show(Install.WhyNot(r) + "\n\nThe installed MSP-DASH (" + Install.Pretty(installed) + ") opens instead.", "MSP-DASH");
                    }
                    else if (running) { SingleInstance.SignalShow(); Shutdown(0); return; }   // same version, already open: bring it up
                    var pass = string.Join(" ", args.Select(a => "\"" + a + "\""));
                    if (from != null) { st.UpdatedFrom = from; st.Save(); }
                    Process.Start(new ProcessStartInfo(Install.InstalledExe, pass) { UseShellExecute = false });
                    Shutdown(0);
                    return;
                }
                new MainWindow().Show();   // first time on this PC: the setup wizard (it installs the app at the end)
                return;
            }

            // One app at a time: a second start brings the open one to the front. After an update the old copy is still
            // closing, so wait for it.
            if (!SingleInstance.TryTake(After(args, "-updated") != null ? 20000 : 0)) { SingleInstance.SignalShow(); Shutdown(0); return; }
            SingleInstance.Listen(this);
            if (!st.SetupDone) { new MainWindow().Show(); return; }
            if (Has(args, "-Flash")) { var w = new MainWindow(); w.OpenFlash(); w.Show(); return; }
            if (After(args, "-updated") is string u) { st.UpdatedFrom = u; st.Save(); }
            new AppWindow().Show();
        }
    }
}
