// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// AppWindow.cs - the installed app (1a): the app's pages (web\app.html, packed in this exe) in Edge WebView2, and a
// status bar with the version in the bottom right corner (green, with a click to install, when an update is out).
// The pages talk to the boards through Bridge (the PC does the network work: no browser limits on plain http).
using System;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.Wpf;

namespace MspDashSetup
{
    public class AppWindow : Window
    {
        const string Host = "app.msp-dash";
        readonly WebView2 _web = new WebView2();
        readonly TextBlock _status = new TextBlock { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(12, 0, 0, 0), FontSize = 12 };
        readonly Button _version = new Button { Padding = new Thickness(10, 2, 10, 2), Margin = new Thickness(0, 3, 8, 3), FontSize = 12, BorderThickness = new Thickness(1) };
        readonly AppState _st = AppState.Load();
        UpdateInfo _update;
        Bridge _bridge;
        static readonly Brush Navy = new SolidColorBrush(Color.FromRgb(0x08, 0x10, 0x22));

        public AppWindow()
        {
            Title = "MSP-DASH"; Width = 1360; Height = 860; WindowStartupLocation = WindowStartupLocation.CenterScreen; Background = Navy;
            try { Icon = System.Windows.Media.Imaging.BitmapFrame.Create(new Uri("pack://application:,,,/app.ico")); } catch { }
            var dock = new DockPanel();
            var bar = new DockPanel { Height = 30, Background = new SolidColorBrush(Color.FromRgb(0x05, 0x0B, 0x1A)) };
            DockPanel.SetDock(bar, Dock.Bottom);
            DockPanel.SetDock(_version, Dock.Right);
            bar.Children.Add(_version); bar.Children.Add(_status);
            dock.Children.Add(bar); dock.Children.Add(_web);
            Content = dock;
            SetVersion(false, "Checking for updates...");
            _version.Click += VersionClick;
            Loaded += async (s, e) => { await StartWeb(); await AfterUpdate(); await CheckUpdate(); };
            Closed += (s, e) => _bridge?.Dispose();
        }

        public void Recheck() => Dispatcher.BeginInvoke(new Action(async () => await CheckUpdate()));   // the channel changed
        public void Status(string t) => Dispatcher.BeginInvoke(new Action(() => _status.Text = t));

        void SetVersion(bool green, string tip)
        {
            _version.Content = Install.Pretty(Install.MyTag) + (green ? "   update ready" : "");
            _version.Background = green ? new SolidColorBrush(Color.FromRgb(0x16, 0xA3, 0x4A)) : Brushes.Transparent;
            _version.Foreground = green ? Brushes.White : new SolidColorBrush(Color.FromRgb(0x7F, 0x93, 0xAD));
            _version.BorderBrush = green ? Brushes.White : new SolidColorBrush(Color.FromRgb(0x2A, 0x3A, 0x55));
            _version.ToolTip = tip;
        }

        // ---- the page ----
        static string LoaderDir()
        {
            var pa = (Environment.GetEnvironmentVariable("PROCESSOR_ARCHITECTURE") ?? "").ToUpperInvariant();   // this process's own architecture
            var arch = pa == "ARM64" ? "arm64" : Environment.Is64BitProcess ? "x64" : "x86";
            var dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MSP-DASH", "wv2", Install.MyTag + "-" + arch);
            var dll = Path.Combine(dir, "WebView2Loader.dll");
            if (!File.Exists(dll))
            {
                Directory.CreateDirectory(dir);
                using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream("wv2." + arch + ".WebView2Loader.dll"))
                using (var f = File.Create(dll + ".tmp")) s.CopyTo(f);
                File.Move(dll + ".tmp", dll);
            }
            return dir;
        }

        async Task StartWeb()
        {
            try
            {
                CoreWebView2Environment.SetLoaderDllFolderPath(LoaderDir());
                try { CoreWebView2Environment.GetAvailableBrowserVersionString(); }
                catch (WebView2RuntimeNotFoundException) { NoRuntime(); return; }
                var data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MSP-DASH", "WebView2");
                var env = await CoreWebView2Environment.CreateAsync(null, data);
                await _web.EnsureCoreWebView2Async(env);
                var core = _web.CoreWebView2;
                core.Settings.AreDevToolsEnabled = true;
                core.Settings.IsStatusBarEnabled = false;
                core.AddWebResourceRequestedFilter("https://" + Host + "/*", CoreWebView2WebResourceContext.All);
                core.WebResourceRequested += (s, e) => Serve(core, e);
                _bridge = new Bridge(this, core, _st);
                core.WebMessageReceived += (s, e) => _bridge.OnMessage(e.WebMessageAsJson);
                core.Navigate("https://" + Host + "/app.html");
            }
            catch (Exception ex) { Status("The app's window could not start: " + ex.Message); }
        }
        void NoRuntime()
        {
            var t = new TextBlock { Margin = new Thickness(40), FontSize = 16, TextWrapping = TextWrapping.Wrap,
                Text = "This PC is missing Microsoft Edge WebView2 (Windows 11 has it; some Windows 10 PCs do not). Install the \"Evergreen Bootstrapper\" from Microsoft, then open MSP-DASH again: https://go.microsoft.com/fwlink/p/?LinkId=2124703" };
            ((DockPanel)Content).Children.Remove(_web); ((DockPanel)Content).Children.Add(t);
        }

        // https://app.msp-dash/<file>: the pages packed in this exe (web\*); /copy/<board>/<file>: the pulled copies
        void Serve(CoreWebView2 core, CoreWebView2WebResourceRequestedEventArgs e)
        {
            var path = Uri.UnescapeDataString(new Uri(e.Request.Uri).AbsolutePath.TrimStart('/'));
            Stream body = null;
            if (path.StartsWith("copy/") || path.StartsWith("clusters/"))
            {
                var parts = path.Split('/');
                if (parts.Length == 3 && parts[1].IndexOfAny(Path.GetInvalidFileNameChars()) < 0 && parts[2].IndexOfAny(Path.GetInvalidFileNameChars()) < 0 && !parts[1].Contains("..") && !parts[2].Contains(".."))
                {
                    var f = Path.Combine(parts[0] == "copy" ? AppState.CopiesDir : AppState.ClustersDir, parts[1], parts[2]);
                    if (File.Exists(f)) body = new MemoryStream(File.ReadAllBytes(f));
                }
            }
            else body = Assembly.GetExecutingAssembly().GetManifestResourceStream("web/" + path);
            if (body == null) { e.Response = core.Environment.CreateWebResourceResponse(null, 404, "Not found", ""); return; }
            var ext = Path.GetExtension(path).ToLowerInvariant();
            var type = ext == ".html" ? "text/html; charset=utf-8" : ext == ".js" ? "text/javascript; charset=utf-8" : ext == ".css" ? "text/css; charset=utf-8" :
                       ext == ".json" ? "application/json" : ext == ".svg" ? "image/svg+xml" : ext == ".png" ? "image/png" : ext == ".jpg" ? "image/jpeg" : "application/octet-stream";
            e.Response = core.Environment.CreateWebResourceResponse(body, 200, "OK", "Content-Type: " + type + "\r\nCache-Control: no-store");
        }

        // ---- updates ----
        async Task CheckUpdate()
        {
            var ch = AppUpdate.Channel(Install.MyTag);
            if (ch == "dev") { SetVersion(false, "A dev build: it does not look for updates"); Status(""); return; }
            SetVersion(false, "Checking for updates...");
            string why = "";
            bool home = await Task.Run(() => AppUpdate.OnHomeNetwork(_st, out why));
            if (!home) { SetVersion(false, why); Status(why); return; }
            _update = await AppUpdate.Check(Install.MyTag, _st.ChannelOrDefault);
            if (_update != null) { SetVersion(true, "Click to see what's new and install " + Install.Pretty(_update.Tag)); Status(Install.Pretty(_update.Tag) + " is out. Click the green version in the corner."); }
            else { SetVersion(false, "Up to date" + (why.Length > 0 ? " (" + why + ")" : "")); Status(why); }
        }
        async void VersionClick(object s, RoutedEventArgs e)
        {
            if (_update == null)
            {
                var w0 = new WhatsNewWindow(this, "MSP-DASH " + Install.Pretty(Install.MyTag), "This is the newest version.\n\nUpdates are checked when the app opens, on your home WiFi" +
                    (string.IsNullOrWhiteSpace(_st.HomeSsid) ? " (set it in Settings)." : " (" + _st.HomeSsid + ")."), "OK", null);
                w0.ShowDialog(); return;
            }
            var w = new WhatsNewWindow(this, "What's new in " + Install.Pretty(_update.Tag), _update.Notes, "Update", "Later");
            if (w.ShowDialog() != true) return;
            _version.IsEnabled = false;
            try
            {
                var err = await AppUpdate.Apply(_update, _st, Status);
                if (err == null) { Application.Current.Shutdown(); return; }
                Status(err); MessageBox.Show(this, err, "MSP-DASH");
            }
            catch (Exception ex) { Status("Update failed: " + ex.Message); }
            _version.IsEnabled = true;
        }
        // Just updated: What's new, once
        async Task AfterUpdate()
        {
            var st = _st;   // the same object the pages save boards into, so nothing writes the flag back
            if (string.IsNullOrEmpty(st.UpdatedFrom)) return;
            var notes = st.PendingTag == Install.MyTag ? st.PendingNotes : null;
            if (notes == null) { var u = await AppUpdate.Check(st.UpdatedFrom, st.ChannelOrDefault); notes = u?.Notes; }
            st.UpdatedFrom = null; st.PendingNotes = null; st.PendingTag = null; st.Save();
            new WhatsNewWindow(this, "Updated to " + Install.Pretty(Install.MyTag), notes, "OK", null).ShowDialog();
        }
    }
}
