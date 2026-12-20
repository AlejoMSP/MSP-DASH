// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// AppUpdate.cs - the installed app updating itself (1a). Only on the home WiFi (AppState.HomeSsid; a PC with no WiFi
// connected, on a cable, counts as home), once at start-up.
//   release builds (tag 2026-12-20): GitHub's latest release; What's new = the notes of every release after this one
//   test builds (tag test.42): the "setup-test" pre-release that installer.yml refreshes on every build
//   dev builds: never
// The new exe is downloaded, checked against the sha256 GitHub lists for it, run with -install through Windows'
// permission prompt (it copies itself to Program Files), and opened with -updated <old tag> (What's new, once).
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Web.Script.Serialization;

namespace MspDashSetup
{
    public class UpdateInfo { public string Tag, Url, Sha, Notes; }

    public static class AppUpdate
    {
        const string Api = "https://api.github.com/repos/AlejoMSP/MSP-DASH";
        static readonly HttpClient Http = new HttpClient { Timeout = TimeSpan.FromSeconds(300) };
        static AppUpdate()
        {
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            Http.DefaultRequestHeaders.UserAgent.ParseAdd("MSP-DASH-app");
        }

        public static string Channel(string tag) => tag.StartsWith("test.") ? "test" : Regex.IsMatch(tag, "^\\d{4}-\\d{2}-\\d{2}") ? "release" : "dev";

        // The WiFi network this PC is on now ("" = none: a cable, or WiFi off)
        public static string CurrentSsid()
        {
            try
            {
                var psi = new ProcessStartInfo("netsh", "wlan show interfaces") { UseShellExecute = false, RedirectStandardOutput = true, CreateNoWindow = true, StandardOutputEncoding = Encoding.UTF8 };
                using (var p = Process.Start(psi))
                {
                    var o = p.StandardOutput.ReadToEnd(); p.WaitForExit(3000);
                    var m = Regex.Match(o, "^\\s*SSID\\s*:\\s*(.+?)\\s*$", RegexOptions.Multiline);   // SSID, not BSSID
                    return m.Success ? m.Groups[1].Value : "";
                }
            }
            catch { return ""; }
        }
        public static bool OnHomeNetwork(AppState st, out string why)
        {
            var now = CurrentSsid();
            if (string.IsNullOrWhiteSpace(st.HomeSsid)) { why = "Set your home WiFi in Settings"; return now.Length == 0; }
            if (now.Length == 0) { why = ""; return true; }   // on a cable
            if (string.Equals(now, st.HomeSsid, StringComparison.Ordinal)) { why = ""; return true; }
            why = "Not on " + st.HomeSsid + ": updates are checked at home";
            return false;
        }

        static async Task<string> Get(string url)
        {
            using (var r = await Http.GetAsync(url)) { if (!r.IsSuccessStatusCode) return null; return await r.Content.ReadAsStringAsync(); }
        }
        static string S(Dictionary<string, object> d, string k) => d != null && d.TryGetValue(k, out var v) && v != null ? v.ToString() : "";
        static void Asset(Dictionary<string, object> rel, UpdateInfo u)
        {
            if (rel.TryGetValue("assets", out var ao) && ao is ArrayList al)
                foreach (Dictionary<string, object> a in al)
                    if (S(a, "name") == "MSP-DASH-Setup.exe")
                    {
                        u.Url = S(a, "browser_download_url");
                        var d = S(a, "digest");
                        u.Sha = d.StartsWith("sha256:") ? d.Substring(7).ToLowerInvariant() : null;
                    }
        }

        // A newer version, or null (none, no internet, or a dev build)
        public static async Task<UpdateInfo> Check(string mine)
        {
            var js = new JavaScriptSerializer { MaxJsonLength = int.MaxValue };
            try
            {
                var ch = Channel(mine);
                if (ch == "test")
                {
                    var t = await Get(Api + "/releases/tags/setup-test"); if (t == null) return null;
                    var rel = js.Deserialize<Dictionary<string, object>>(t);
                    var tag = S(rel, "name");   // "test.43": the build it holds
                    if (!tag.StartsWith("test.") || !int.TryParse(tag.Substring(5), out var theirs) || !int.TryParse(mine.Substring(5), out var ours) || theirs <= ours) return null;
                    var u = new UpdateInfo { Tag = tag, Notes = S(rel, "body") };
                    Asset(rel, u);
                    return u.Url == null ? null : u;
                }
                if (ch == "release")
                {
                    var t = await Get(Api + "/releases?per_page=30"); if (t == null) return null;
                    var list = js.Deserialize<ArrayList>(t).Cast<Dictionary<string, object>>()
                        .Where(r => !(r.TryGetValue("prerelease", out var pr) && pr is bool b && b) && !(r.TryGetValue("draft", out var dr) && dr is bool d && d))
                        .Where(r => Regex.IsMatch(S(r, "tag_name"), "^\\d{4}-\\d{2}-\\d{2}"))
                        .Where(r => CompareTags(S(r, "tag_name"), mine) > 0)
                        .OrderByDescending(r => S(r, "tag_name"), Comparer<string>.Create(CompareTags)).ToList();
                    if (list.Count == 0) return null;
                    var u = new UpdateInfo { Tag = S(list[0], "tag_name"), Notes = string.Join("\n\n", list.Select(r => "## " + S(r, "tag_name") + "\n" + S(r, "body"))) };
                    Asset(list[0], u);
                    return u.Url == null ? null : u;
                }
            }
            catch { }
            return null;
        }
        // "2026-12-08" < "2026-12-08.2" < "2026-12-09"
        public static int CompareTags(string a, string b)
        {
            Func<string, (string, int)> split = t => { var p = t.Split('.'); return (p[0], p.Length > 1 && int.TryParse(p[1], out var n) ? n : 1); };
            var (da, na) = split(a); var (db, nb) = split(b);
            int c = string.CompareOrdinal(da, db);
            return c != 0 ? c : na.CompareTo(nb);
        }

        // Download, check, install (permission prompt), open the new one. Returns null if the app is restarting, else why not.
        public static async Task<string> Apply(UpdateInfo u, AppState st, Action<string> status)
        {
            if (u.Sha == null) return "GitHub did not list a checksum for it, so it was not installed.";
            status("Downloading " + Install.Pretty(u.Tag) + "...");
            var bytes = await Http.GetByteArrayAsync(u.Url);
            string sha; using (var h = SHA256.Create()) sha = BitConverter.ToString(h.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
            if (sha != u.Sha) return "The download did not match GitHub's checksum, so it was not installed.";
            var tmp = Path.Combine(Path.GetTempPath(), "MSP-DASH-" + u.Tag + ".exe");
            File.WriteAllBytes(tmp, bytes);
            status("Installing (Windows asks for permission)...");
            int r = await Task.Run(() => Install.Elevate(tmp));
            try { File.Delete(tmp); } catch { }
            if (r != 0) return r == -1 ? "Windows' permission prompt was closed: not installed." : "Installing failed (code " + r + ").";
            st.PendingNotes = u.Notes; st.PendingTag = u.Tag; st.Save();
            Process.Start(new ProcessStartInfo(Install.InstalledExe, "-updated \"" + Install.MyTag + "\"") { UseShellExecute = false });
            return null;
        }
    }
}
