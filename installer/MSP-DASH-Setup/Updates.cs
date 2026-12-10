// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Updates.cs - keeping the app and the project copy current:
//   the app: at start-up it asks GitHub for the latest release; a newer one shows a bar with Update. On the click it
//     downloads that release's MSP-DASH-Setup.exe, checks it against the sha256 GitHub lists for it, puts it in place
//     of this one (the shortcut keeps working) and restarts. Builds not made by a release ("dev") never ask.
//   the project copy: on the Flash page, with "Build from my copy", it checks whether the copy is behind GitHub and
//     offers "Update my copy" (git pull, only when it can go straight forward: changes made on this PC are kept).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Reflection;
using System.Security.Cryptography;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows;

namespace MspDashSetup
{
    public partial class MainWindow
    {
        static string MyTag => Assembly.GetExecutingAssembly().GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion?.Split('+')[0] ?? "dev";
        string _updUrl, _updSha, _updTag;

        // "2026-12-08" < "2026-12-08.2" < "2026-12-09"
        static int CompareTags(string a, string b)
        {
            Func<string, (string, int)> split = t => { var p = t.Split('.'); return (p[0], p.Length > 1 && int.TryParse(p[1], out var n) ? n : 1); };
            var (da, na) = split(a); var (db, nb) = split(b);
            int c = string.CompareOrdinal(da, db);
            return c != 0 ? c : na.CompareTo(nb);
        }

        async Task CheckSelfUpdate()
        {
            CleanOldExe();
            if (MyTag == "dev" || !System.Text.RegularExpressions.Regex.IsMatch(MyTag, "^\\d{4}-\\d{2}-\\d{2}")) return;
            try
            {
                ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
                var req = new System.Net.Http.HttpRequestMessage(System.Net.Http.HttpMethod.Get, "https://api.github.com/repos/AlejoMSP/MSP-DASH/releases/latest");
                req.Headers.UserAgent.ParseAdd("MSP-DASH-Setup");
                using (var c = new System.Threading.CancellationTokenSource(TimeSpan.FromSeconds(10)))
                using (var r = await Http.SendAsync(req, c.Token))
                {
                    if (!r.IsSuccessStatusCode) return;
                    var j = new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(await r.Content.ReadAsStringAsync());
                    var tag = Str(j, "tag_name");
                    if (CompareTags(tag, MyTag) <= 0) return;
                    foreach (Dictionary<string, object> a in (System.Collections.ArrayList)j["assets"])
                        if (Str(a, "name") == "MSP-DASH-Setup.exe")
                        {
                            _updUrl = Str(a, "browser_download_url");
                            var d = Str(a, "digest");
                            _updSha = d.StartsWith("sha256:") ? d.Substring(7).ToLowerInvariant() : null;
                        }
                    if (_updUrl == null) return;
                    _updTag = tag;
                    UpdText.Text = "A newer setup is out (" + tag + "; this one is " + MyTag + ")";
                    UpdBar.Visibility = Visibility.Visible;
                }
            }
            catch { }   // no internet, GitHub busy: just no bar
        }

        async void SelfUpdateClick(object s, RoutedEventArgs e)
        {
            if (_running) { MessageBox.Show(this, "Wait for the current job to finish first.", "MSP-DASH Setup"); return; }
            if (_updSha == null) { MessageBox.Show(this, "GitHub did not list a checksum for the new setup, so it is not installed. Download it from the Releases page instead.", "MSP-DASH Setup"); return; }
            UpdBtn.IsEnabled = false; UpdText.Text = "Downloading " + _updTag + "...";
            try
            {
                var bytes = await Http.GetByteArrayAsync(_updUrl);
                string sha;
                using (var h = SHA256.Create()) sha = BitConverter.ToString(h.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
                if (sha != _updSha) { UpdText.Text = "The download did not match GitHub's checksum: not installed"; UpdBtn.IsEnabled = true; return; }
                var me = Process.GetCurrentProcess().MainModule.FileName;
                var old = me + ".old";
                if (File.Exists(old)) File.Delete(old);
                File.Move(me, old);                // Windows lets a running program be renamed, not overwritten
                try { File.WriteAllBytes(me, bytes); }
                catch { File.Move(old, me); throw; }
                var args = string.Join(" ", Environment.GetCommandLineArgs().Skip(1).Select(a => "\"" + a + "\""));
                Process.Start(new ProcessStartInfo(me, args) { UseShellExecute = false });
                Application.Current.Shutdown();
            }
            catch (Exception ex) { UpdText.Text = "Update failed: " + ex.Message; UpdBtn.IsEnabled = true; }
        }
        static void CleanOldExe()
        {
            try { var old = Process.GetCurrentProcess().MainModule.FileName + ".old"; if (File.Exists(old)) File.Delete(old); } catch { }
        }

        // ---- is the project copy behind GitHub? ----
        bool _checkingBehind;
        async Task CheckBehind()
        {
            if (_checkingBehind || !Directory.Exists(System.IO.Path.Combine(Repo, ".git"))) return;
            var git = Setup.Git(); if (git == null) return;
            _checkingBehind = true;
            try
            {
                if (await Setup.Run(git, "-C \"" + Repo + "\" fetch --quiet", null, l => { }) != 0) { FBehindRow.Visibility = Visibility.Collapsed; return; }
                string behind = "", changed = "";
                await Setup.Run(git, "-C \"" + Repo + "\" rev-list --count HEAD..@{u}", null, l => behind += l.Trim());
                await Setup.Run(git, "-C \"" + Repo + "\" status --porcelain --untracked-files=no", null, l => changed += l + "\n");
                int n = int.TryParse(behind, out var x) ? x : 0;
                if (n == 0)
                {
                    // confirm the check actually ran, instead of just going quiet - a collapsed row with no
                    // prior feedback reads the same as "didn't check" as it does as "nothing to pull"
                    FBehindBtn.IsEnabled = false;
                    FBehind.Text = "Up to date.";
                    FBehindRow.Visibility = Visibility.Visible;
                    await Task.Delay(1500);
                    FBehindRow.Visibility = Visibility.Collapsed;
                    return;
                }
                FBehind.Text = "Your copy is " + n + " change" + (n == 1 ? "" : "s") + " behind GitHub." + (changed.Trim().Length > 0 ? " (You changed files here: they are kept.)" : "");
                FBehindBtn.IsEnabled = true;
                FBehindRow.Visibility = Visibility.Visible;
            }
            finally { _checkingBehind = false; }
        }
        async void PullClick(object s, RoutedEventArgs e)
        {
            var git = Setup.Git(); if (git == null) return;
            FBehindBtn.IsEnabled = false; FBehind.Text = "Updating...";
            var log = "";
            int c = await Setup.Run(git, "-C \"" + Repo + "\" pull --ff-only", null, l => log += l + "\n");
            Log(log);
            if (c == 0) { FBehind.Text = "Up to date."; await Task.Delay(1500); FBehindRow.Visibility = Visibility.Collapsed; }
            else { FBehind.Text = "Could not update it straight forward (your changes and GitHub's overlap). Sort it out in that folder with git."; }
        }
    }
}
