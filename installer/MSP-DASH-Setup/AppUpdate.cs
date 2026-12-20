// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// AppUpdate.cs - the installed app updating itself (1a). Only on the home WiFi (AppState.HomeSsid; a PC with no WiFi
// connected, on a cable, counts as home), once at start-up.
// The channel is the user's (Settings, 1a.2): Stable = the newest full release (2026-12-20), Nightly = the newest
// nightly-YYYY-MM-DD pre-release (nightly.yml; the app in it is "nightly.YYYY-MM-DD"). A newer one, or the other
// channel's after a switch, shows as the green version. What's new = the notes of each one after this. Dev builds never.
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

        public static string Channel(string tag) => tag.StartsWith("test.") ? "test" : tag.StartsWith("nightly.") ? "nightly" : Regex.IsMatch(tag, "^\\d{4}-\\d{2}-\\d{2}") ? "release" : "dev";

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

        // GitHub's releases, newest first (drafts left out)
        public static async Task<List<Dictionary<string, object>>> Releases()
        {
            var t = await Get(Api + "/releases?per_page=60"); if (t == null) return null;
            return new JavaScriptSerializer { MaxJsonLength = int.MaxValue }.Deserialize<ArrayList>(t).Cast<Dictionary<string, object>>()
                .Where(r => !(r.TryGetValue("draft", out var dr) && dr is bool d && d)).ToList();
        }
        // The releases of a channel, newest first: "stable" = the full releases (2026-12-20), "nightly" = nightly-YYYY-MM-DD
        // "test" = the setup-test pre-release (the app only, built on every push: test.N)
        public static List<Dictionary<string, object>> OfChannel(List<Dictionary<string, object>> all, string channel) =>
            channel == "test" ? all.Where(r => S(r, "tag_name") == "setup-test").ToList()
            : channel == "nightly"
                ? all.Where(r => S(r, "tag_name").StartsWith("nightly-")).OrderByDescending(r => S(r, "created_at"), StringComparer.Ordinal).ToList()
                : all.Where(r => !(r.TryGetValue("prerelease", out var pr) && pr is bool b && b) && Regex.IsMatch(S(r, "tag_name"), "^\\d{4}-\\d{2}-\\d{2}"))
                     .OrderByDescending(r => S(r, "tag_name"), Comparer<string>.Create(CompareTags)).ToList();
        // The version an app build of that release carries: the release's title for a nightly (nightly.2026-12-21), its tag otherwise
        public static string VersionOf(Dictionary<string, object> r) => S(r, "tag_name").StartsWith("nightly-") || S(r, "tag_name") == "setup-test" ? S(r, "name") : S(r, "tag_name");
        // When GitHub published it (UTC)
        static DateTime? Published(Dictionary<string, object> r) =>
            DateTime.TryParse(S(r, "published_at"), System.Globalization.CultureInfo.InvariantCulture, System.Globalization.DateTimeStyles.AdjustToUniversal | System.Globalization.DateTimeStyles.AssumeUniversal, out var t) ? t : (DateTime?)null;

        // The newest version of the channel when it is not this one (an update, or a switch of channel), else null
        public static async Task<UpdateInfo> Check(string mine, string channel)
        {
            try
            {
                if (Channel(mine) == "dev") return null;
                var all = await Releases(); if (all == null) return null;
                var list = OfChannel(all, channel);
                if (list.Count == 0 || VersionOf(list[0]) == mine) return null;
                // Never a downgrade: a release published before this exe was built is older code (a nightly from this
                // morning against a test build from this afternoon), whatever its name says
                var built = Install.MyBuildTime; var pub = Published(list[0]);
                if (mine == Install.MyTag && built != null && pub != null && pub.Value <= built.Value) return null;
                var newer = list.TakeWhile(r => VersionOf(r) != mine).Take(10).ToList();
                var u = new UpdateInfo { Tag = VersionOf(list[0]), Notes = string.Join("\n\n", newer.Select(r => "## " + VersionOf(r) + "\n" + S(r, "body"))) };
                Asset(list[0], u);
                return u.Url == null ? null : u;
            }
            catch { return null; }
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
            if (r != 0) return Install.WhyNot(r);
            st.PendingNotes = u.Notes; st.PendingTag = u.Tag; st.Save();
            Process.Start(new ProcessStartInfo(Install.InstalledExe, "-updated \"" + Install.MyTag + "\"") { UseShellExecute = false });
            return null;
        }
    }
}
