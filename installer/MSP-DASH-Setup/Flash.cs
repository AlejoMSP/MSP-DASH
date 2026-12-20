// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Flash.cs - the Flash page: put firmware on a board over USB or over WiFi, built from this PC's copy (with its WiFi
// settings) or taken from the latest GitHub release (checked against manifest.json's sha256).
//   Over WiFi the boards are found the way tools\boards.ps1 finds them: a UDP broadcast "MSPDASH?" (port 47474) that
//   the hub and screens answer, then the hub's /boards.json (screens) and /aircore.json (the gauge driver), and each
//   screen's /fw.json for which board it is (1.43 or 1.75).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Ports;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media;
using System.Windows.Navigation;

namespace MspDashSetup
{
    public class BoardInfo
    {
        public string Key, Label, Script, ScriptArgs, BuildDir, Sketch, Fqbn, Release, Hint;
    }
    public class FoundBoard
    {
        public string Key, Name, Ip, Mac, Kind; public int Build; public bool Online = true;
        public CheckBox Box;
    }

    public partial class MainWindow
    {
        const string ScreensFqbn = "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB";
        const string S3Fqbn = "esp32:esp32:esp32s3:CDCOnBoot=cdc";
        static readonly string EspHint = "Shows up as a USB serial device. Not listed? Hold BOOT while plugging it in, then Refresh.";
        static readonly BoardInfo[] AllBoards =
        {
            new BoardInfo { Key = "hub", Label = "Hub (ESP32 DevKitC)", Script = "build-hub.ps1", ScriptArgs = "", BuildDir = @"build\hub", Sketch = "esp32-input",
                Fqbn = "esp32:esp32:esp32:FlashFreq=40,FlashMode=dio,PartitionScheme=min_spiffs", Release = "hub-esp32-devkitc",
                Hint = "Usually shows up as a Silicon Labs CP210x or CH340 port." },
            new BoardInfo { Key = "s143", Label = "Screen, Waveshare AMOLED 1.43\"", Script = "build-screens.ps1", ScriptArgs = "-Board 1.43", BuildDir = @"build\screens",
                Sketch = "esp32s3-amoled-bsp-base", Fqbn = ScreensFqbn, Release = "screens-waveshare-amoled-1.43", Hint = EspHint },
            new BoardInfo { Key = "s175", Label = "Screen, Waveshare AMOLED 1.75\"", Script = "build-screens.ps1", ScriptArgs = "-Board 1.75", BuildDir = @"build\screens-1.75",
                Sketch = "esp32s3-amoled-bsp-base", Fqbn = ScreensFqbn, Release = "screens-waveshare-amoled-1.75", Hint = EspHint },
            new BoardInfo { Key = "s3", Label = "Gauge driver (ESP32-S3 Super Mini)", Script = "build-aircore.ps1", ScriptArgs = "-S3", BuildDir = @"build\aircore-s3",
                Sketch = "aircore", Fqbn = S3Fqbn, Release = "aircore-esp32-s3-supermini", Hint = EspHint },
            new BoardInfo { Key = "zero", Label = "Gauge driver (Waveshare ESP32-S3-Zero)", Script = "build-aircore.ps1", ScriptArgs = "-Zero", BuildDir = @"build\aircore-zero",
                Sketch = "aircore", Fqbn = S3Fqbn, Release = "aircore-esp32-s3-zero", Hint = "First time: hold its BOOT button while plugging in the USB-C, then Refresh." },
            new BoardInfo { Key = "devkitc", Label = "Gauge driver (ESP32 DevKitC)", Script = "build-aircore.ps1", ScriptArgs = "", BuildDir = @"build\aircore",
                Sketch = "aircore", Fqbn = "esp32:esp32:esp32", Release = "aircore-esp32-devkitc", Hint = "Usually shows up as a Silicon Labs CP210x or CH340 port." },
        };
        static BoardInfo BoardOf(string key) => AllBoards.FirstOrDefault(b => b.Key == key);
        static readonly HttpClient Http = new HttpClient { Timeout = TimeSpan.FromSeconds(300) };
        readonly List<FoundBoard> _found = new List<FoundBoard>();

        // ---- opening the page ----
        void GoFlashClick(object s, RoutedEventArgs e) { _flashMode = true; ShowPage(6); }
        void PrepareFlash()
        {
            var hw = Directory.Exists(Repo) ? Setup.LoadHardware(Repo) : new Setup.Hardware();
            var keys = new List<string> { "hub" };
            if (hw.S143) keys.Add("s143");
            if (hw.S175) keys.Add("s175");
            if (hw.Gauge != "none") keys.Add(hw.Gauge);
            var prev = (FBoard.SelectedItem as ComboBoxItem)?.Tag as string;
            FBoard.Items.Clear();
            foreach (var k in keys) FBoard.Items.Add(new ComboBoxItem { Content = BoardOf(k).Label, Tag = k });
            FBoard.SelectedIndex = Math.Max(0, keys.IndexOf(prev ?? (hw.S143 ? "s143" : keys.Last())));
            if (FPw.Password.Length == 0) { var saved = AppState.Load().OtaPw; FPw.Password = saved.Length > 0 ? saved : ReadOtaPassword(); }
            if (!_srcInit) { _srcInit = true; if (AppState.Load().ChannelOrDefault != "stable") FNightly.IsChecked = true; else FRelease.IsChecked = true; }
            RefreshPorts();
            FlashModeChanged(null, null);
            if (FWifi.IsChecked == true && _found.Count == 0) _ = Discover();
        }
        string ReadOtaPassword()
        {
            try
            {
                var m = Regex.Match(File.ReadAllText(System.IO.Path.Combine(Repo, @"esp32-input\wifi_config.h")), "^\\s*#define\\s+OTA_PASSWORD\\s+\"([^\"]*)\"", RegexOptions.Multiline);
                return m.Success ? m.Groups[1].Value.Replace("\\\"", "\"").Replace("\\\\", "\\") : "";
            }
            catch { return ""; }
        }
        void FlashModeChanged(object s, RoutedEventArgs e)
        {
            if (FUsbPanel == null || FWifiPanel == null) return;   // still loading
            bool usb = FUsb.IsChecked == true;
            FUsbPanel.Visibility = usb ? Visibility.Visible : Visibility.Collapsed;
            FWifiPanel.Visibility = usb ? Visibility.Collapsed : Visibility.Visible;
            FFirst.Visibility = usb && Prebuilt ? Visibility.Visible : Visibility.Collapsed;
            if (Prebuilt && Src != _shownSrc && _page == 6) { _shownSrc = Src; _ = RefreshGhLatest(); }
            var b = BoardOf((FBoard.SelectedItem as ComboBoxItem)?.Tag as string);
            FUsbHint.Text = b?.Hint ?? "";
            if (!usb && _found.Count == 0 && _page == 6 && !_finding) _ = Discover();
            if (FBuild.IsChecked == true && _page == 6) _ = CheckBehind(); else FBehindRow.Visibility = Visibility.Collapsed;
        }
        void PortsRefreshClick(object s, RoutedEventArgs e) => RefreshPorts();
        void RefreshPorts()
        {
            var names = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            try
            {
                using (var q = new System.Management.ManagementObjectSearcher("SELECT Name FROM Win32_PnPEntity WHERE Name LIKE '%(COM%'"))
                    foreach (var o in q.Get())
                    {
                        var n = o["Name"] as string ?? "";
                        var m = Regex.Match(n, "\\((COM\\d+)\\)");
                        if (m.Success) names[m.Groups[1].Value] = n.Replace(m.Value, "").Trim();
                    }
            }
            catch { }
            var prev = (FPort.SelectedItem as ComboBoxItem)?.Tag as string;
            FPort.Items.Clear();
            foreach (var p in SerialPort.GetPortNames().Distinct().OrderBy(x => x.Length).ThenBy(x => x))
                FPort.Items.Add(new ComboBoxItem { Content = p + (names.TryGetValue(p, out var n) ? "   " + n : ""), Tag = p });
            if (FPort.Items.Count == 0) FPort.Items.Add(new ComboBoxItem { Content = "No ports: plug a board in, then Refresh", Tag = null });
            FPort.SelectedIndex = 0;
            for (int i = 0; i < FPort.Items.Count; i++) if ((FPort.Items[i] as ComboBoxItem)?.Tag as string == prev) FPort.SelectedIndex = i;
        }

        // ---- finding the boards on the network ----
        bool _finding;
        void FindClick(object s, RoutedEventArgs e) { if (!_finding) _ = Discover(); }

        // ---- Stable / Nightly (1a.2): each channel's manifest.json (tools/release-build.sh) says every board's build ----
        bool _srcInit; string _shownSrc;
        bool Prebuilt => FRelease.IsChecked == true || FNightly.IsChecked == true;
        string Src => FNightly.IsChecked == true ? "nightly" : "stable";
        void AdvancedChanged(object s, RoutedEventArgs e)
        {
            bool adv = FAdvanced.IsChecked == true;
            FBuild.Visibility = adv ? Visibility.Visible : Visibility.Collapsed;
            if (!adv && FBuild.IsChecked == true) FRelease.IsChecked = true;
            if (adv) FBuild.IsChecked = true;
        }
        static readonly Dictionary<string, (string tag, Dictionary<string, object> man)> _manifests = new Dictionary<string, (string, Dictionary<string, object>)>();   // shared with the app's Boards tab (Bridge "fwlatest")
        internal static void ForgetManifests() => _manifests.Clear();
        internal static async Task<(string tag, Dictionary<string, object> man)> Manifest(string src)
        {
            if (_manifests.TryGetValue(src, out var m)) return m;
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            string url;
            if (src == "nightly")
            {
                var all = await AppUpdate.Releases();
                var top = all == null ? null : AppUpdate.OfChannel(all, "nightly").FirstOrDefault();
                if (top == null) throw new Exception("No nightly build on GitHub yet.");
                url = Setup.RepoWeb + "/releases/download/" + Str(top, "tag_name") + "/manifest.json";
            }
            else url = Setup.RepoWeb + "/releases/latest/download/manifest.json";
            var man = new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(await GetText(url, 30));
            return _manifests[src] = (Str(man, "tag"), man);
        }
        // the build of each kind of board in a manifest: hub, screen, gauge
        internal static Dictionary<string, int?> BuildsOf(Dictionary<string, object> man)
        {
            var d = new Dictionary<string, int?> { { "hub", null }, { "screen", null }, { "gauge", null } };
            foreach (Dictionary<string, object> f in (System.Collections.ArrayList)man["files"])
            {
                var fw = Str(f, "firmware"); var k = fw == "hub" ? "hub" : fw == "screens" ? "screen" : fw == "aircore" ? "gauge" : null;
                if (k != null && !d[k].HasValue) d[k] = Int(f, "build");
            }
            return d;
        }
        // The first builds that remember the WiFi, fixed address and update password built into a board (hub 96 /
        // screens 279): a release or nightly has none built in, so an older one sent over WiFi would cut the board off.
        const int HubKeepsWifi = 96, ScreensKeepWifi = 279;
        readonly Dictionary<string, int?> _ghLatest = new Dictionary<string, int?>();
        async Task RefreshGhLatest()
        {
            var parts = new List<string>();
            foreach (var src in new[] { "stable", "nightly" })
            {
                try
                {
                    var (tag, man) = await Manifest(src); var b = BuildsOf(man);
                    parts.Add((src == "stable" ? "Stable " : "Nightly ") + tag.Replace("nightly-", "") + ":  hub " + (b["hub"]?.ToString() ?? "?") + " · screens " + (b["screen"]?.ToString() ?? "?") + " · gauge " + (b["gauge"]?.ToString() ?? "?"));
                    if (src == Src) { _ghLatest.Clear(); foreach (var kv in b) _ghLatest[kv.Key] = kv.Value; }
                }
                catch (Exception ex) { parts.Add((src == "stable" ? "Stable" : "Nightly") + ": " + (ex.Message.StartsWith("No nightly") ? ex.Message : "not reachable")); }
            }
            FGhLatest.Text = string.Join("     ", parts);
            foreach (var f in _found.Where(x => x.Box != null))
                if (_ghLatest.TryGetValue(f.Kind, out var want) && want.HasValue)
                    f.Box.Foreground = (Brush)FindResource(f.Build == want.Value ? "Green" : "Amber");
        }
        // "Update all": tick every board on the network that is not on the chosen channel's build, then flash them
        void UpdateAllClick(object s, RoutedEventArgs e)
        {
            if (_running || _finding) return;
            if (!Prebuilt) { MessageBox.Show(this, "Pick Stable or Nightly first.", "MSP-DASH"); return; }
            _settingAll = true;
            int n = 0;
            foreach (var f in _found.Where(x => x.Box != null))
            {
                bool behind = f.Box.IsEnabled && _ghLatest.TryGetValue(f.Kind, out var want) && want.HasValue && f.Build != want.Value;
                f.Box.IsChecked = behind; if (behind) n++;
            }
            _settingAll = false; UpdateSelectAllState();
            if (n == 0) { MessageBox.Show(this, "Every board found is already on " + (Src == "nightly" ? "the nightly" : "the stable") + " build.", "MSP-DASH"); return; }
            NextClick(null, null);   // the Flash button: checks, then runs
        }

        // ---- select all ----
        bool _settingAll;
        void SelectAllChanged(object s, RoutedEventArgs e)
        {
            if (_settingAll) return;
            bool check = FAll.IsChecked == true;
            _settingAll = true;
            foreach (var f in _found) if (f.Box != null && f.Box.IsEnabled) f.Box.IsChecked = check;
            _settingAll = false;
        }
        void UpdateSelectAllState()
        {
            if (_settingAll) return;
            var boxes = _found.Where(f => f.Box != null && f.Box.IsEnabled).Select(f => f.Box).ToList();
            _settingAll = true;
            if (boxes.Count == 0) FAll.IsChecked = false;
            else if (boxes.All(b => b.IsChecked == true)) FAll.IsChecked = true;
            else if (boxes.All(b => b.IsChecked == false)) FAll.IsChecked = false;
            else FAll.IsChecked = null;
            _settingAll = false;
        }

        async Task Discover()
        {
            _finding = true;
            FFound.Text = "Searching the network...";
            FGhLatest.Text = "GitHub: checking...";
            _manifests.Clear();
            FList.Children.Clear();
            _found.Clear();
            _settingAll = true; FAll.IsChecked = false; _settingAll = false;
            var hw = Directory.Exists(Repo) ? Setup.LoadHardware(Repo) : new Setup.Hardware();
            var ghTask = RefreshGhLatest();
            try
            {
                var answers = await Task.Run(() => UdpAsk(2000));
                foreach (var a in answers) _found.Add(a);
                var hub = _found.FirstOrDefault(f => f.Kind == "hub");
                var hubAddr = hub?.Ip ?? "msp-dash-hub.local";
                var js = new JavaScriptSerializer();
                Http.DefaultRequestHeaders.ConnectionClose = true;
                try
                {
                    var bj = js.Deserialize<Dictionary<string, object>>(await GetText("http://" + hubAddr + "/boards.json", 5));
                    if (hub == null && bj.TryGetValue("hub", out var ho) && ho is Dictionary<string, object> h)
                        _found.Add(hub = new FoundBoard { Kind = "hub", Name = "Hub", Ip = Str(h, "ip"), Build = Int(h, "build") });
                    if (bj.TryGetValue("screens", out var so) && so is System.Collections.ArrayList list)
                        foreach (Dictionary<string, object> sc in list)
                        {
                            var ip = Str(sc, "ip");
                            if (ip == "" || ip == "0.0.0.0" || _found.Any(f => f.Ip == ip)) continue;
                            _found.Add(new FoundBoard { Kind = "screen", Name = Str(sc, "name"), Ip = ip, Build = Int(sc, "build"), Online = sc.TryGetValue("online", out var on) && on is bool ob && ob });
                        }
                }
                catch { }
                if (hub != null)
                {
                    try
                    {
                        var aj = js.Deserialize<Dictionary<string, object>>(await GetText("http://" + hub.Ip + "/aircore.json", 5));
                        if (aj.TryGetValue("gauges", out var go) && go is System.Collections.ArrayList gl)
                            foreach (Dictionary<string, object> g in gl)
                                // One board can drive two gauges (tach and speedo) and reports one "gauges" entry per
                                // gauge, both with the same mac: one row per board here, not one row per gauge.
                                if (Int(g, "age") < 5000 && !_found.Any(x => x.Kind == "gauge" && x.Mac == Str(g, "mac")))
                                {
                                    // Aircore 16 on says which board it is (hub 99 passes it on): that picks the file, since the
                                    // S3 Super Mini and the S3-Zero files drive the coils on different pins. Older ones: the Hardware page.
                                    var said = Str(g, "board");
                                    var key = said == "s3" || said == "zero" || said == "devkitc" ? said : hw.Gauge == "none" ? null : hw.Gauge;
                                    if (key != null && said != "" && hw.Gauge != "none" && hw.Gauge != said)
                                        Log("gauge driver " + Str(g, "mac") + " says it is " + BoardOf(said).Label + "; the Hardware page says " + (BoardOf(hw.Gauge)?.Label ?? hw.Gauge) + ". Using the board's own answer.");
                                    _found.Add(new FoundBoard { Kind = "gauge", Name = "Gauge driver", Mac = Str(g, "mac"), Ip = "via hub", Build = Int(g, "build"), Key = key });
                                }
                    }
                    catch { }
                }
                foreach (var f in _found.Where(x => x.Kind == "screen"))
                {
                    f.Key = "s143";   // screens before 252 were all 1.43
                    try { var fj = js.Deserialize<Dictionary<string, object>>(await GetText("http://" + f.Ip + "/fw.json", 3)); if (Str(fj, "board").EndsWith("1.75")) f.Key = "s175"; } catch { }
                }
                if (hub != null) hub.Key = "hub";
            }
            catch (Exception ex) { Log("search: " + ex.Message); }
            await ghTask;
            foreach (var f in _found.OrderBy(x => x.Kind == "hub" ? 0 : x.Kind == "screen" ? 1 : 2).ThenBy(x => x.Name))
            {
                var prefix = (f.Kind == "hub" ? "Hub" : f.Kind == "screen" ? "Screen \"" + f.Name + "\"" : "Gauge driver") + "   " +
                    (f.Key != null ? BoardOf(f.Key).Label.Replace("Screen, ", "").Replace("Gauge driver ", "") : "(set its type on the Hardware page)");
                var suffix = "   build " + f.Build + (f.Online ? "" : "   offline");
                f.Box = new CheckBox { Content = prefix, IsEnabled = f.Key != null && f.Online, IsChecked = false };
                if (_ghLatest.TryGetValue(f.Kind, out var ghLatest) && ghLatest.HasValue)
                    f.Box.Foreground = (Brush)FindResource(f.Build == ghLatest.Value ? "Green" : "Amber");
                f.Box.Checked += (s, e) => UpdateSelectAllState();
                f.Box.Unchecked += (s, e) => UpdateSelectAllState();
                var row = new StackPanel { Orientation = Orientation.Horizontal };
                row.Children.Add(f.Box);
                // IP is its own control, not inside the CheckBox's content, so clicking it opens the board's page
                // instead of toggling the checkbox. Gauge drivers have no page of their own (reached via the hub).
                if (f.Kind == "gauge")
                {
                    row.Children.Add(new TextBlock { Text = "   " + f.Mac + " via the hub", VerticalAlignment = VerticalAlignment.Center });
                }
                else
                {
                    var ipText = new TextBlock { Text = "   ", VerticalAlignment = VerticalAlignment.Center };
                    var link = new Hyperlink(new Run(f.Ip)) { NavigateUri = new Uri("http://" + f.Ip) };
                    link.RequestNavigate += (s, e) => { try { Process.Start(new ProcessStartInfo(e.Uri.ToString()) { UseShellExecute = true }); } catch (Exception ex) { Log("open " + e.Uri + ": " + ex.Message); } e.Handled = true; };
                    ipText.Inlines.Add(link);
                    row.Children.Add(ipText);
                }
                row.Children.Add(new TextBlock { Text = suffix, VerticalAlignment = VerticalAlignment.Center });
                FList.Children.Add(row);
            }
            FFound.Text = _found.Count == 0 ? "No boards found. They must be on the same network as this PC (the hub joins your home WiFi)." :
                _found.Count + " found. Tick the ones to flash.";
            UpdateSelectAllState();
            _finding = false;
        }
        internal static string Str(Dictionary<string, object> d, string k) => d.TryGetValue(k, out var v) && v != null ? v.ToString() : "";
        internal static int Int(Dictionary<string, object> d, string k) => d.TryGetValue(k, out var v) && v != null && int.TryParse(v.ToString(), out var i) ? i : 0;
        internal static async Task<string> GetText(string url, int seconds)
        {
            using (var c = new System.Threading.CancellationTokenSource(TimeSpan.FromSeconds(seconds)))
            using (var r = await Http.GetAsync(url, c.Token)) { r.EnsureSuccessStatusCode(); return await r.Content.ReadAsStringAsync(); }
        }
        internal static List<FoundBoard> UdpAsk(int ms)
        {
            var outp = new List<FoundBoard>();
            var targets = new List<IPAddress> { IPAddress.Broadcast };
            try
            {
                foreach (var ni in NetworkInterface.GetAllNetworkInterfaces().Where(n => n.OperationalStatus == OperationalStatus.Up))
                    foreach (var ua in ni.GetIPProperties().UnicastAddresses.Where(u => u.Address.AddressFamily == AddressFamily.InterNetwork && u.IPv4Mask != null))
                    {
                        var a = ua.Address.GetAddressBytes(); var m = ua.IPv4Mask.GetAddressBytes();
                        if (a[0] == 127 || (a[0] == 169 && a[1] == 254)) continue;
                        targets.Add(new IPAddress(a.Select((b, i) => (byte)(b | ~m[i])).ToArray()));
                    }
            }
            catch { }
            using (var u = new UdpClient(0) { EnableBroadcast = true })
            {
                u.Client.ReceiveTimeout = 250;
                var ask = Encoding.ASCII.GetBytes("MSPDASH?");
                var end = DateTime.Now.AddMilliseconds(ms); int round = 0; var t0 = DateTime.Now;
                while (DateTime.Now < end)
                {
                    if (round < 3 && (DateTime.Now - t0).TotalMilliseconds >= 400 * round)
                    { foreach (var t in targets) try { u.Send(ask, ask.Length, new IPEndPoint(t, 47474)); } catch { } round++; }
                    try
                    {
                        var from = new IPEndPoint(IPAddress.Any, 0);
                        var p = Encoding.ASCII.GetString(u.Receive(ref from)).Split(' ');
                        if (p.Length >= 4 && p[0] == "MSPDASH" && !outp.Any(x => x.Ip == from.Address.ToString()))
                            outp.Add(new FoundBoard { Kind = p[1], Name = p[2].Replace('_', ' '), Ip = from.Address.ToString(), Build = int.TryParse(p[3], out var b) ? b : 0 });
                    }
                    catch { }
                }
            }
            return outp;
        }

        // ---- the run ----
        async Task RunFlash()
        {
            _running = true; _flashDone = false;
            bool usb = FUsb.IsChecked == true, release = Prebuilt, first = FFirst.IsChecked == true;
            var src = Src;
            var repo = Repo; var pw = FPw.Password;
            var port = (FPort.SelectedItem as ComboBoxItem)?.Tag as string;
            var board = BoardOf((FBoard.SelectedItem as ComboBoxItem)?.Tag as string);
            var picked = _found.Where(f => f.Box?.IsChecked == true).OrderBy(f => f.Kind == "hub" ? 0 : f.Kind == "screen" ? 1 : 2).ToList();   // hub, screens, gauge driver
            if (release && !usb)
            {
                // A release or nightly has no WiFi built in: only send it to boards that remember theirs, and only a build that reads it back
                string stop = null;
                try
                {
                    var b = BuildsOf((await Manifest(src)).man);
                    if (picked.Any(f => f.Kind == "hub") && (b["hub"] ?? 0) < HubKeepsWifi) stop = "That build of the hub (" + b["hub"] + ") is older than hub " + HubKeepsWifi + ": it would forget your WiFi. Use Nightly, or USB.";
                    else if (picked.Any(f => f.Kind == "screen") && (b["screen"] ?? 0) < ScreensKeepWifi) stop = "That build of the screens (" + b["screen"] + ") is older than screens " + ScreensKeepWifi + ": they would forget your WiFi. Use Nightly, or USB.";
                    var old = picked.FirstOrDefault(f => (f.Kind == "hub" && f.Build < HubKeepsWifi) || (f.Kind == "screen" && f.Build < ScreensKeepWifi));
                    if (stop == null && old != null) stop = (old.Kind == "hub" ? "The hub" : "Screen " + old.Name) + " runs build " + old.Build + ", which has not saved its WiFi yet. Flash it once with Advanced: build from my copy, then Stable and Nightly work.";
                }
                catch (Exception ex) { stop = "Could not read the " + src + " build list: " + ex.Message; }
                if (stop != null) { _running = false; _flashDone = true; NowText.Text = "Not started"; Log(stop); MessageBox.Show(this, stop, "MSP-DASH"); BNext.Visibility = Visibility.Visible; BNext.Content = "Flash another"; return; }
            }
            _steps.Clear();
            if (usb)
            {
                if (release)
                {
                    string file = null;
                    _steps.Add(new StepVm { Name = "Download " + board.Release + (first ? "-full" : "") + ".bin", Weight = 25, Work = async st => (file = await DownloadRelease(st, src, board.Release, first)) != null });
                    _steps.Add(new StepVm { Name = "Flash over USB (" + port + ")", Weight = 55, Work = st => EsptoolFlash(st, port, file, first) });
                }
                else
                {
                    _steps.Add(new StepVm { Name = "Build " + board.Label, Weight = 60, Work = st => RunScript(st, repo, board.Script + " " + board.ScriptArgs) });
                    _steps.Add(new StepVm { Name = "Flash over USB (" + port + ")", Weight = 25, Work = st => ArduinoUpload(st, repo, board, port) });
                }
                _steps.Add(new StepVm { Name = "Watching it start (serial)", Weight = 15, Work = st => WatchSerial(st, port, 40) });
            }
            else if (release)
            {
                var files = new Dictionary<string, string>();
                foreach (var key in picked.Select(p => p.Key).Distinct())
                {
                    var b = BoardOf(key);
                    _steps.Add(new StepVm { Name = "Download " + b.Release + ".bin", Weight = 10, Work = async st => { var f = await DownloadRelease(st, src, b.Release, false); files[key] = f; return f != null; } });
                }
                foreach (var f in picked)
                {
                    var target = f;
                    _steps.Add(new StepVm { Name = "Send to " + (target.Kind == "gauge" ? "the gauge driver (through the hub)" : target.Name + " (" + target.Ip + ")"), Weight = 30,
                        Work = st => SendOverWifi(st, target, files[target.Key], pw) });
                }
            }
            else
            {
                foreach (var g in picked.GroupBy(p => p.Key))
                {
                    var b = BoardOf(g.Key); var list = g.ToList();
                    string extra = g.Key == "hub" ? " -Upload -Ip " + list[0].Ip :
                                   list[0].Kind == "screen" ? " -Upload -Ips " + string.Join(",", list.Select(x => "'" + x.Ip + "'")) :
                                   " -Upload -Mac '" + list[0].Mac + "'";
                    _steps.Add(new StepVm { Name = "Build and send: " + b.Label + (list.Count > 1 ? " (" + list.Count + ")" : ""), Weight = 60,
                        Work = st => RunScript(st, repo, b.Script + " " + b.ScriptArgs + extra) });
                }
            }
            int total = Math.Max(1, _steps.Sum(x => x.Weight)), done = 0; bool ok = true;
            foreach (var st in _steps)
            {
                st.State = "working"; st.Busy = true; Now(st.Name + "..."); Log("== " + st.Name);
                SetRing(done + st.Weight / 3.0, total);
                bool r;
                try { r = await st.Work(st); } catch (Exception ex) { Log(ex.Message); r = false; }
                st.Busy = false; st.Pct = 100;
                if (!r) { if (!st.Failed) st.State = "failed"; ok = false; break; }
                if (st.State == "working") st.State = "done";
                done += st.Weight; SetRing(done, total);
            }
            _running = false; _flashDone = true;
            if (ok && pw.Length > 0) try { var st0 = AppState.Load(); st0.OtaPw = pw; st0.Save(); } catch { }   // remembered for next time (this Windows user only)
            NowText.Text = ok ? "Done" : "Stopped: see the step marked failed";
            if (!ok) Details.IsExpanded = true;
            BNext.Visibility = Visibility.Visible; BNext.Content = "Flash another";
            BBack.Visibility = Visibility.Hidden;
        }

        // A build script in the repo, through PowerShell (-Command, so a list of addresses passes as a list)
        async Task<bool> RunScript(StepVm st, string repo, string scriptAndArgs)
        {
            int c = await Setup.Run("powershell.exe", "-NoProfile -ExecutionPolicy Bypass -Command \"& .\\tools\\" + scriptAndArgs.Replace("\"", "'") + "; exit $LASTEXITCODE\"", repo, l =>
            {
                Log(l);
                var m = Regex.Match(l, "^\\s*(Sketch uses|Uploading|Sending|Writing at|.*-> )");
                if (m.Success) Now(l.Trim().Length > 70 ? l.Trim().Substring(0, 70) + "..." : l.Trim());
            });
            return c == 0;
        }
        async Task<bool> ArduinoUpload(StepVm st, string repo, BoardInfo b, string port)
        {
            if (port == null) { st.State = "failed: no port"; Log("Pick the board's port (plug it in, then Refresh)."); return false; }
            var cli = Setup.ArduinoCli() ?? "arduino-cli";
            int c = await Setup.Run(cli, "upload -p " + port + " --fqbn " + b.Fqbn + " --input-dir \"" + System.IO.Path.Combine(repo, b.BuildDir) + "\" \"" + System.IO.Path.Combine(repo, b.Sketch) + "\"", repo, l => { Log(l); ShowPctFromEsptool(st, l); });
            return c == 0;
        }
        void ShowPctFromEsptool(StepVm st, string l)
        {
            var m = Regex.Match(l, "\\((\\d+) ?%\\)");
            if (m.Success) Dispatcher.BeginInvoke(new Action(() => { st.Busy = false; st.Pct = int.Parse(m.Groups[1].Value); }));
        }
        static string Esptool()
        {
            var root = Environment.ExpandEnvironmentVariables(@"%LOCALAPPDATA%\Arduino15\packages\esp32\tools\esptool_py");
            try { return Directory.GetFiles(root, "esptool.exe", SearchOption.AllDirectories).OrderByDescending(f => f).FirstOrDefault(); } catch { return null; }
        }
        // esptool 5 spells its commands with dashes (write-flash); 4 with underscores
        static bool Esptool5(string exe) { try { return Directory.GetParent(exe).FullName.Split('\\').Any(x => Regex.IsMatch(x, "^v?5\\.")); } catch { return false; } }
        async Task<bool> EsptoolFlash(StepVm st, string port, string file, bool first)
        {
            if (port == null) { st.State = "failed: no port"; Log("Pick the board's port (plug it in, then Refresh)."); return false; }
            var et = Esptool();
            if (et == null) { st.State = "failed: no esptool"; Log("esptool not found: it comes with the ESP32 core (run Setup's Install first)."); return false; }
            bool v5 = Esptool5(et);
            string wf = v5 ? "write-flash" : "write_flash", er = v5 ? "erase-region" : "erase_region", nr = v5 ? "no-reset" : "no_reset";
            if (first)   // bootloader, partitions and app in one, from address 0 (the gaps clear the board's saved settings)
                return await Setup.Run(et, "--chip auto --port " + port + " --baud 460800 " + wf + " 0x0 \"" + file + "\"", null, l => { Log(l); ShowPctFromEsptool(st, l); }) == 0;
            // keep its settings: the app at 0x10000, and the "which app to start" sector cleared so it starts that one
            if (await Setup.Run(et, "--chip auto --port " + port + " --baud 460800 --after " + nr + " " + er + " 0xe000 0x2000", null, Log) != 0) return false;
            return await Setup.Run(et, "--chip auto --port " + port + " --baud 460800 " + wf + " 0x10000 \"" + file + "\"", null, l => { Log(l); ShowPctFromEsptool(st, l); }) == 0;
        }
        async Task<bool> WatchSerial(StepVm st, string port, int seconds)
        {
            SerialPort sp = null;
            var end = DateTime.Now.AddSeconds(seconds);
            while (DateTime.Now < end && sp == null)   // a USB-C board comes back as a new port after the reset: keep trying
            {
                try { sp = new SerialPort(port, 115200) { ReadTimeout = 500, DtrEnable = false, RtsEnable = false }; sp.Open(); }
                catch { sp?.Dispose(); sp = null; await Task.Delay(500); }
            }
            if (sp == null) { st.State = "port gone"; Log("Could not open " + port + " again: the board may have restarted on another port. That is fine."); return true; }
            using (sp)
            {
                st.Busy = false;
                var t0 = DateTime.Now;
                while (DateTime.Now < end)
                {
                    try { var line = await Task.Run(() => { try { return sp.ReadLine(); } catch (TimeoutException) { return null; } }); if (line != null) Log("  | " + line.TrimEnd()); }
                    catch { break; }
                    st.Pct = Math.Min(100, (DateTime.Now - t0).TotalSeconds * 100 / seconds);
                }
            }
            return true;
        }

        // ---- the latest release ----
        async Task<string> DownloadRelease(StepVm st, string src, string name, bool full)
        {
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            var (tag, man) = await Manifest(src);
            var want = name + (full ? "-full" : "") + ".bin";
            Dictionary<string, object> entry = null;
            foreach (Dictionary<string, object> f in (System.Collections.ArrayList)man["files"]) if (Str(f, "file") == want) entry = f;
            if (entry == null) { st.State = "failed: not in release"; Log((src == "nightly" ? "The nightly " : "The release ") + tag + " has no " + want + "."); return null; }
            var dir = System.IO.Path.Combine(System.IO.Path.GetTempPath(), "MSP-DASH", tag);
            Directory.CreateDirectory(dir);
            var path = System.IO.Path.Combine(dir, want);
            Log("release " + tag + ": " + want + ", build " + Str(entry, "build"));
            var bytes = await Http.GetByteArrayAsync(Setup.RepoWeb + "/releases/download/" + tag + "/" + want);
            string sha;
            using (var h = SHA256.Create()) sha = BitConverter.ToString(h.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
            if (sha != Str(entry, "sha256").ToLowerInvariant() || bytes.Length != Int(entry, "size"))
            { st.State = "failed: checksum"; Log("The download does not match the release's sha256: not used."); return null; }
            File.WriteAllBytes(path, bytes);
            Log("checked: sha256 " + sha.Substring(0, 16) + "...");
            return path;
        }
        async Task<bool> SendOverWifi(StepVm st, FoundBoard b, string file, string pw)
        {
            string url = b.Kind == "gauge"
                ? "http://" + _found.First(f => f.Kind == "hub").Ip + "/aircore/update?pw=" + Uri.EscapeDataString(pw) + "&mac=" + Uri.EscapeDataString(b.Mac)
                : "http://" + b.Ip + "/update?pw=" + Uri.EscapeDataString(pw);
            using (var form = new MultipartFormDataContent())
            {
                var fc = new ByteArrayContent(File.ReadAllBytes(file));
                fc.Headers.ContentType = new System.Net.Http.Headers.MediaTypeHeaderValue("application/octet-stream");
                form.Add(fc, "firmware", System.IO.Path.GetFileName(file));
                Now("Sending (the board checks it, then restarts)...");
                var r = await Http.PostAsync(url, form);
                var t = await r.Content.ReadAsStringAsync();
                Log(((int)r.StatusCode) + " " + t.Trim());
                if (!r.IsSuccessStatusCode) { st.State = (int)r.StatusCode == 403 ? "failed: password" : "failed"; return false; }
            }
            return true;
        }
    }
}
