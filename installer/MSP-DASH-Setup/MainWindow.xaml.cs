// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// MainWindow.xaml.cs - the pages and the install run. The work itself is in Setup.cs.
using System;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;
using Path = System.Windows.Shapes.Path;

namespace MspDashSetup
{
    public class StepVm : INotifyPropertyChanged
    {
        public event PropertyChangedEventHandler PropertyChanged;
        void N(string p) => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(p));
        public string Name { get; set; }
        public int Weight { get; set; }
        string _state = "waiting"; public string State { get => _state; set { _state = value; N(nameof(State)); N(nameof(StateBrush)); } }
        double _pct; public double Pct { get => _pct; set { _pct = value; N(nameof(Pct)); } }
        bool _busy; public bool Busy { get => _busy; set { _busy = value; N(nameof(Busy)); } }
        public bool Failed => _state.StartsWith("failed");
        public Brush StateBrush => (Brush)new BrushConverter().ConvertFromString(
            _state == "done" || _state.StartsWith("already") || _state == "skipped" ? "#00DCFF" : Failed ? "#FF5A5A" : _state == "waiting" ? "#7F93AD" : "#FFB020");
        public Func<StepVm, Task<bool>> Work { get; set; }
    }

    public partial class MainWindow : Window
    {
        static readonly string[] PageNames = { "Welcome", "Install", "Hardware", "WiFi", "Installing", "Done" };
        int _page;
        bool _running, _wifiInit, _flashMode, _flashDone;
        readonly ObservableCollection<StepVm> _steps = new ObservableCollection<StepVm>();
        string Repo => System.IO.Path.Combine(FolderBox.Text.Trim(), "MSP-DASH");

        public MainWindow()
        {
            InitializeComponent();
            VersionText.Text = MyTag == "dev" ? "dev build" : "v" + MyTag;
            StepList.ItemsSource = _steps;
            FolderBox.TextChanged += (s, e) => FolderNote.Text = "The project goes into " + Repo + ". If it is already there, it is updated.";
            DrawRing(0);
            var saved = Setup.SavedRepo();
            if (saved != null) FolderBox.Text = System.IO.Path.GetDirectoryName(saved);
            if (Environment.GetCommandLineArgs().Any(a => a.Equals("-Flash", StringComparison.OrdinalIgnoreCase)) && saved != null && Directory.Exists(saved))
            { _flashMode = true; ShowPage(6); }
            else ShowPage(0);
            Loaded += async (s, e) => { if (!Install.IsInstalledCopy) await CheckSelfUpdate(); };   // the installed app updates itself (AppWindow)
        }

        // Opened from the app's Flash button (or -Flash): straight to the Flash page
        public void OpenFlash() { _flashMode = true; ShowPage(6); }

        // "Install the app only": copy it to Program Files and open it, no build tools
        void AppOnlyClick(object s, RoutedEventArgs e)
        {
            var err = Install.Finish(null);
            if (err != null) { MessageBox.Show(this, err, "MSP-DASH Setup"); return; }
            OpenInstalledApp();
        }
        bool _installedOk;
        void OpenInstalledApp()
        {
            try { Process.Start(new ProcessStartInfo(Install.InstalledExe) { UseShellExecute = false }); } catch (Exception ex) { MessageBox.Show(this, ex.Message, "MSP-DASH Setup"); return; }
            Close();
        }

        // ---- frame ----
        void TitleDrag(object s, MouseButtonEventArgs e) { if (e.ButtonState == MouseButtonState.Pressed) DragMove(); }
        void MinClick(object s, RoutedEventArgs e) => WindowState = WindowState.Minimized;
        void CloseClick(object s, RoutedEventArgs e)
        {
            if (_running && MessageBox.Show(this, "Setup is still running. Close anyway? What was installed stays.", "MSP-DASH Setup", MessageBoxButton.YesNo, MessageBoxImage.Warning) != MessageBoxResult.Yes) return;
            Close();
        }

        void ShowPage(int p)
        {
            _page = p;
            var pages = new FrameworkElement[] { P0, P1, P2, P3, P4, P5, P6 };
            for (int i = 0; i < pages.Length; i++) pages[i].Visibility = i == p ? Visibility.Visible : Visibility.Collapsed;
            Rail.Children.Clear();
            var names = _flashMode ? new[] { "Flash" } : PageNames;
            for (int i = 0; i < names.Length; i++)
            {
                var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 18) };
                var on = _flashMode || i == p; var past = !_flashMode && i < p;
                var dot = new Ellipse { Width = 12, Height = 12, Margin = new Thickness(0, 0, 14, 0), VerticalAlignment = VerticalAlignment.Center,
                    Fill = on ? (Brush)FindResource("Cyan") : past ? new SolidColorBrush(Color.FromArgb(0x99, 0, 0xDC, 0xFF)) : Brushes.Transparent,
                    Stroke = (Brush)FindResource(on || past ? "Cyan" : "Dim"), StrokeThickness = 1.5 };
                if (on) dot.Effect = new System.Windows.Media.Effects.DropShadowEffect { Color = Color.FromRgb(0, 0xDC, 0xFF), BlurRadius = 14, ShadowDepth = 0, Opacity = 0.9 };
                row.Children.Add(dot);
                row.Children.Add(new TextBlock { Text = names[i].ToUpperInvariant(), FontFamily = (FontFamily)FindResource("Head"), FontSize = 14,
                    Foreground = (Brush)FindResource(on ? "Ink" : "Dim") });
                Rail.Children.Add(row);
            }
            BBack.Visibility = p > 0 && p < 4 ? Visibility.Visible : Visibility.Hidden;
            BNext.Visibility = p == 4 ? Visibility.Hidden : Visibility.Visible;
            BNext.Content = p == 3 ? "Install" : p == 5 ? "Close" : p == 6 ? "Flash" : "Next";
            if (p == 6) PrepareFlash();
            if (p == 1) Detect();
            if (p == 2) LoadHardware();
            if (p == 3) PrepareWifi();
        }

        void BackClick(object s, RoutedEventArgs e) { if (_page > 0) ShowPage(_page - 1); }
        void NextClick(object s, RoutedEventArgs e)
        {
            if (_page == 5) { if (_installedOk && !Install.IsInstalledCopy) OpenInstalledApp(); else Close(); return; }
            if (_page == 4 && _flashDone) { _flashDone = false; ShowPage(6); return; }
            if (_page == 6)
            {
                if (FUsb.IsChecked == true && (FPort.SelectedItem as ComboBoxItem)?.Tag == null) { MessageBox.Show(this, "Plug the board in and pick its port (Refresh after plugging it in).", "MSP-DASH Setup"); return; }
                if (FWifi.IsChecked == true && !_found.Any(f => f.Box?.IsChecked == true)) { MessageBox.Show(this, "Tick at least one board found on the network.", "MSP-DASH Setup"); return; }
                LogBox.Clear(); DrawRing(0); ShowPage(4); _ = RunFlash(); return;
            }
            if (_page == 0)
            {
                var f = FolderBox.Text.Trim();
                if (f.Length < 3 || !System.IO.Path.IsPathRooted(f)) { MessageBox.Show(this, "Pick a full folder path, like C:\\code.", "MSP-DASH Setup"); return; }
                if (f.Contains(" ")) { MessageBox.Show(this, "Pick a folder without spaces in its path (the ESP32 tools do not like them), like C:\\code.", "MSP-DASH Setup"); return; }
                if (Directory.Exists(Repo) && !Directory.Exists(System.IO.Path.Combine(Repo, ".git")))
                { MessageBox.Show(this, Repo + " is already there and is not the project. Pick another folder.", "MSP-DASH Setup"); return; }
            }
            if (_page == 2 && H143.IsChecked != true && H175.IsChecked != true) { MessageBox.Show(this, "Pick at least one screen.", "MSP-DASH Setup"); return; }
            if (_page == 3 && !WifiReady()) return;
            if (_page == 3) { ShowPage(4); _ = RunAll(); return; }
            ShowPage(_page + 1);
        }

        void BrowseClick(object s, RoutedEventArgs e)
        {
            using (var d = new System.Windows.Forms.FolderBrowserDialog { Description = "The folder MSP-DASH goes into", SelectedPath = FolderBox.Text })
                if (d.ShowDialog() == System.Windows.Forms.DialogResult.OK) FolderBox.Text = d.SelectedPath;
        }
        void HardwareDocClick(object s, RoutedEventArgs e) => Open(Setup.RepoWeb + "/blob/main/docs/HARDWARE.md");
        static void Open(string what) { try { Process.Start(new ProcessStartInfo(what) { UseShellExecute = true }); } catch { } }

        // ---- page 1: what is there ----
        void Detect()
        {
            SGit.Text = Setup.Git() != null ? "already installed" : "will be installed";
            SCode.Text = Setup.CodeBin() != null ? "already installed" : "will be installed";
            SArduino.Text = Setup.ArduinoCli() != null && Setup.RepoLibsThere(Repo) ? "already installed" : "will be installed";
        }
        // ---- page 2 ----
        void LoadHardware()
        {
            if (!File.Exists(Setup.HardwarePath(Repo))) return;
            var h = Setup.LoadHardware(Repo);
            H143.IsChecked = h.S143; H175.IsChecked = h.S175;
            GNone.IsChecked = h.Gauge == "none"; GS3.IsChecked = h.Gauge == "s3"; GZero.IsChecked = h.Gauge == "zero"; GDevkit.IsChecked = h.Gauge == "devkitc";
        }
        Setup.Hardware ReadHardware() => new Setup.Hardware
        {
            S143 = H143.IsChecked == true, S175 = H175.IsChecked == true,
            Gauge = GS3.IsChecked == true ? "s3" : GZero.IsChecked == true ? "zero" : GDevkit.IsChecked == true ? "devkitc" : "none",
        };
        // ---- page 3 ----
        void PrepareWifi()
        {
            var set = Directory.Exists(Repo) && Setup.WifiSet(Repo);
            WKeep.Visibility = set ? Visibility.Visible : Visibility.Collapsed;
            if (set && !_wifiInit) WKeep.IsChecked = true;
            _wifiInit = true;
            WifiKeepChanged(null, null);
        }
        void WifiKeepChanged(object s, RoutedEventArgs e)
        {
            var keep = WKeep.Visibility == Visibility.Visible && WKeep.IsChecked == true;
            WFields.IsEnabled = !keep && WSkip.IsChecked != true;
            WFields.Opacity = WFields.IsEnabled ? 1 : 0.4;
        }
        bool WifiWanted => WFields.IsEnabled;
        bool WifiReady()
        {
            if (!WifiWanted) return true;
            if (WSsid.Text.Trim().Length == 0) { MessageBox.Show(this, "Type your home network's name, or tick Skip.", "MSP-DASH Setup"); return false; }
            if (WPass.Password.Length > 0 && WPass.Password.Length < 8) { MessageBox.Show(this, "A WiFi password is 8 to 63 characters (blank for an open network).", "MSP-DASH Setup"); return false; }
            return true;
        }

        // ---- page 4: the run ----
        void Log(string line) => Dispatcher.BeginInvoke(new Action(() => { LogBox.AppendText(line + Environment.NewLine); LogBox.ScrollToEnd(); }));
        void Now(string t) => Dispatcher.BeginInvoke(new Action(() => NowText.Text = t));

        async Task RunAll()
        {
            _running = true;
            var repo = Repo; var parent = FolderBox.Text.Trim();
            var hw = ReadHardware();
            bool wantCode = CCode.IsChecked == true, wantHw = CHardware.IsChecked == true, wantTests = CTests.IsChecked == true, wantWifi = WifiWanted;
            string ssid = WSsid.Text.Trim(), pass = WPass.Password, ota = WOta.Password;
            _steps.Clear();
            _steps.Add(new StepVm { Name = "Git", Weight = 10, Work = st => StepGit(st) });
            _steps.Add(new StepVm { Name = "Download the project", Weight = 12, Work = st => StepRepo(st, parent, repo) });
            if (wantCode) _steps.Add(new StepVm { Name = "VS Code", Weight = 10, Work = st => StepCode(st) });
            _steps.Add(new StepVm { Name = "Arduino CLI, ESP32 core, libraries" + (wantHw ? ", board tools" : "") + (wantTests ? ", test tools" : ""), Weight = 58, Work = st => StepArduino(st, repo, wantHw, wantTests) });
            _steps.Add(new StepVm { Name = "Your hardware", Weight = 5, Work = st => Task.FromResult(Quiet(st, () => Setup.SaveHardware(repo, hw))) });
            _steps.Add(new StepVm { Name = "Home WiFi", Weight = 5, Work = st => wantWifi ? Task.FromResult(Quiet(st, () => Setup.WriteWifi(repo, ssid, pass, ota))) : Task.FromResult(Skip(st)) });
            int total = _steps.Sum(x => x.Weight), done = 0;
            bool ok = true;
            foreach (var st in _steps)
            {
                st.State = "working"; st.Busy = true; Now(st.Name + "...");
                Log("== " + st.Name);
                SetRing(done + st.Weight / 3.0, total);
                bool r;
                try { r = await st.Work(st); } catch (Exception ex) { Log(ex.Message); r = false; if (!st.Failed) st.State = "failed"; }
                st.Busy = false; st.Pct = 100;
                if (!r) { if (!st.Failed) st.State = "failed"; ok = false; break; }
                if (st.State == "working") st.State = "done";
                done += st.Weight; SetRing(done, total);
            }
            _running = false;
            Finish(ok);
        }
        bool Quiet(StepVm st, Action a) { a(); Log("saved"); return true; }
        bool Skip(StepVm st) { st.State = "skipped"; Log("skipped"); return true; }
        void SetRing(double v, int total) => Dispatcher.BeginInvoke(new Action(() => DrawRing(Math.Min(100, v * 100.0 / total))));

        async Task<bool> NeedWinget(StepVm st)
        {
            if (Setup.HasWinget()) return true;
            st.State = "failed: no winget";
            Log("winget is missing: install 'App Installer' from the Microsoft Store, then run this again.");
            await Task.Yield(); return false;
        }
        async Task<bool> StepGit(StepVm st)
        {
            if (Setup.Git() != null) { st.State = "already installed"; Log("git: " + Setup.Git()); return true; }
            if (!await NeedWinget(st)) return false;
            Now("Installing Git (Windows may ask for permission)...");
            await Setup.Winget("Git.Git", Log);
            if (Setup.Git() == null) { st.State = "failed"; Log("Git did not install. Install it from git-scm.com, then run this again."); return false; }
            return true;
        }
        async Task<bool> StepRepo(StepVm st, string parent, string repo)
        {
            var git = Setup.Git();
            if (Directory.Exists(System.IO.Path.Combine(repo, ".git")))
            {
                var url = "";
                await Setup.Run(git, "-C \"" + repo + "\" remote get-url origin", null, l => url += l);
                if (!url.Contains("AlejoMSP/MSP-DASH")) { st.State = "failed: another repo"; Log(repo + " holds another repository (" + url + ")."); return false; }
                Now("Updating the project...");
                int c = await Setup.Run(git, "-C \"" + repo + "\" pull --ff-only", null, Log);
                if (c != 0) { st.State = "failed"; Log("git pull did not work (local changes?). Fix it in that folder, then run this again."); return false; }
                st.State = "updated"; return true;
            }
            Directory.CreateDirectory(parent);
            Now("Downloading the project...");
            int r = await Setup.Run(git, "clone --progress " + Setup.RepoUrl + " MSP-DASH", parent, Log);
            if (r != 0) { st.State = "failed"; return false; }
            await Setup.Run(git, "-C \"" + repo + "\" config core.autocrlf true", null, Log);
            return true;
        }
        async Task<bool> StepCode(StepVm st)
        {
            var bin = Setup.CodeBin();
            if (bin == null)
            {
                if (!await NeedWinget(st)) return false;
                Now("Installing VS Code (Windows may ask for permission)...");
                await Setup.Winget("Microsoft.VisualStudioCode", Log);
                bin = Setup.CodeBin();
                if (bin == null) { st.State = "failed"; Log("VS Code did not install. Get it from code.visualstudio.com (it is not needed to build)."); return false; }
            }
            else st.State = "already installed";
            Setup.AddUserPath(bin);
            Log("code command: " + bin);
            return true;
        }
        async Task<bool> StepArduino(StepVm st, string repo, bool hw, bool tests)
        {
            var args = "-NoProfile -ExecutionPolicy Bypass -File tools\\setup-pc.ps1" + (hw ? " -Hardware" : "") + (tests ? " -Tests" : "");
            for (int attempt = 0; attempt < 2; attempt++)
            {
                bool againForPath = false;
                int c = await Setup.Run("powershell.exe", args, repo, l =>
                {
                    Log(l);
                    if (l.StartsWith("== ")) Now(l.Substring(3) + "...");
                    if (l.Contains("not on PATH yet")) againForPath = true;
                });
                if (c == 0) return true;
                if (!againForPath) { st.State = "failed"; return false; }
                Setup.RefreshPath(); Log("(arduino-cli just installed: running again with the new PATH)");
            }
            st.State = "failed"; return false;
        }

        void Finish(bool ok)
        {
            ShowPage(5);
            if (ok)
            {
                try { Setup.SaveRepo(Repo); } catch (Exception ex) { Log("repo: " + ex.Message); }
                var err = Install.Finish(WifiWanted ? WSsid.Text.Trim() : null);   // the app into Program Files, shortcuts, setup done
                _installedOk = err == null;
                if (!_installedOk) { Log(err); try { Setup.MakeFlashShortcut(); } catch { } }
                DoneTitle.Text = "All set";
                DoneText.Text = "MSP-DASH is in " + Repo + ", with everything it needs to build." +
                    (_installedOk ? " The app is installed in " + Install.Dir + "." : " " + err);
                NextText.Text = _installedOk
                    ? "Close opens the app. Later, the MSP-DASH shortcut on your desktop opens it, and new versions install from inside it, without this setup."
                    : "Next: plug in a board and click Flash a board. Later, the MSP-DASH Flash shortcut on your desktop opens straight to it.";
            }
            else
            {
                ShowPage(4);
                NowText.Text = "Stopped: see the step marked failed";
                Details.IsExpanded = true;
                BNext.Visibility = Visibility.Visible; BNext.Content = "Close"; _page = 5;   // Close; run Setup again after fixing it (what installed stays)
            }
            BOpenCode.IsEnabled = Setup.CodeBin() != null;
        }
        void OpenCodeClick(object s, RoutedEventArgs e) { var b = Setup.CodeBin(); if (b != null) Process.Start(new ProcessStartInfo(System.IO.Path.Combine(b, "code.cmd"), "\"" + Repo + "\"") { UseShellExecute = false, CreateNoWindow = true }); }
        void OpenFolderClick(object s, RoutedEventArgs e) => Open(Repo);
        void OpenShellClick(object s, RoutedEventArgs e) { try { Process.Start(new ProcessStartInfo("powershell.exe", "-NoExit") { WorkingDirectory = Repo, UseShellExecute = true }); } catch { } }

        // ---- the ring: a tach-style arc, 270 degrees, with ticks ----
        void DrawRing(double pct)
        {
            Ring.Children.Clear();
            double cx = 115, cy = 115, r = 96, start = 135, sweep = 270;
            Ring.Children.Add(Arc(cx, cy, r, start, sweep, Color.FromArgb(0x30, 0, 0xDC, 0xFF), 14, false));
            for (int i = 0; i <= 10; i++)
            {
                double a = (start + sweep * i / 10.0) * Math.PI / 180, r1 = r - 18, r2 = r - (i % 5 == 0 ? 30 : 24);
                Ring.Children.Add(new Line { X1 = cx + r1 * Math.Cos(a), Y1 = cy + r1 * Math.Sin(a), X2 = cx + r2 * Math.Cos(a), Y2 = cy + r2 * Math.Sin(a),
                    Stroke = new SolidColorBrush(Color.FromArgb(0x90, 0x7F, 0x93, 0xAD)), StrokeThickness = i % 5 == 0 ? 2 : 1 });
            }
            if (pct > 0.3) Ring.Children.Add(Arc(cx, cy, r, start, sweep * pct / 100.0, Color.FromRgb(0, 0xDC, 0xFF), 14, true));
            double na = (start + sweep * pct / 100.0) * Math.PI / 180;
            Ring.Children.Add(new Line { X1 = cx + (r - 34) * Math.Cos(na), Y1 = cy + (r - 34) * Math.Sin(na), X2 = cx + (r + 8) * Math.Cos(na), Y2 = cy + (r + 8) * Math.Sin(na),
                Stroke = (Brush)FindResource("Amber"), StrokeThickness = 3, StrokeEndLineCap = PenLineCap.Round,
                Effect = new System.Windows.Media.Effects.DropShadowEffect { Color = Color.FromRgb(0xFF, 0xB0, 0x20), BlurRadius = 10, ShadowDepth = 0 } });
            RingPct.Text = ((int)Math.Round(pct)).ToString();
        }
        static Path Arc(double cx, double cy, double r, double startDeg, double sweepDeg, Color c, double w, bool glow)
        {
            double a0 = startDeg * Math.PI / 180, a1 = (startDeg + sweepDeg) * Math.PI / 180;
            var fig = new PathFigure { StartPoint = new Point(cx + r * Math.Cos(a0), cy + r * Math.Sin(a0)) };
            fig.Segments.Add(new ArcSegment(new Point(cx + r * Math.Cos(a1), cy + r * Math.Sin(a1)), new Size(r, r), 0, sweepDeg > 180, SweepDirection.Clockwise, true));
            var p = new Path { Data = new PathGeometry(new[] { fig }), Stroke = new SolidColorBrush(c), StrokeThickness = w, StrokeStartLineCap = PenLineCap.Round, StrokeEndLineCap = PenLineCap.Round };
            if (glow) p.Effect = new System.Windows.Media.Effects.DropShadowEffect { Color = c, BlurRadius = 18, ShadowDepth = 0, Opacity = 0.9 };
            return p;
        }
    }
}
