// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// AppState.cs - what the app remembers between runs, in %APPDATA%\MSP-DASH (kept through updates and reinstalls):
//   app.json        setup done, home WiFi name, the boards it has seen, What's new waiting after an update
//   copies\<board>  the app's own copy of each board's settings (Pull / Push): backup.txt, and for a screen its
//                   gauges.json and gauge editor page (the Live view draws the gauges with that page's own code)
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Web.Script.Serialization;

namespace MspDashSetup
{
    public class SavedBoard
    {
        public string Kind { get; set; }      // hub, screen, gauge
        public string Name { get; set; }
        public string Ip { get; set; }
        public string Mac { get; set; }
        public string Board { get; set; }     // s143 / s175 for a screen
        public int Build { get; set; }
        public string LastSeen { get; set; }  // ISO time
    }

    public class AppState
    {
        public bool SetupDone { get; set; }
        public string HomeSsid { get; set; } = "";
        public List<SavedBoard> Boards { get; set; } = new List<SavedBoard>();
        public string UpdatedFrom { get; set; }     // set when an update just went in: the app shows What's new once
        public string PendingNotes { get; set; }    // the notes of that update, saved before the restart
        public string PendingTag { get; set; }
        public string Channel { get; set; }         // "stable" or "nightly" (1a.2): the app's updates and the Flash page's default
        public string OtaPwProtected { get; set; }  // the boards' update password, DPAPI-protected for this Windows user

        [ScriptIgnore] public string ChannelOrDefault => Channel == "stable" || Channel == "nightly" || Channel == "test" ? Channel
            : Install.MyTag.StartsWith("test.") ? "test" : Install.MyTag.StartsWith("nightly.") ? "nightly" : "stable";
        [ScriptIgnore] public string OtaPw   // never written to app.json in the clear
        {
            get
            {
                try { return string.IsNullOrEmpty(OtaPwProtected) ? "" : Encoding.UTF8.GetString(System.Security.Cryptography.ProtectedData.Unprotect(Convert.FromBase64String(OtaPwProtected), null, System.Security.Cryptography.DataProtectionScope.CurrentUser)); }
                catch { return ""; }
            }
            set { OtaPwProtected = string.IsNullOrEmpty(value) ? null : Convert.ToBase64String(System.Security.Cryptography.ProtectedData.Protect(Encoding.UTF8.GetBytes(value), null, System.Security.Cryptography.DataProtectionScope.CurrentUser)); }
        }

        public static string Dir => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "MSP-DASH");
        public static string CopiesDir => Path.Combine(Dir, "copies");
        public static string ClustersDir => Path.Combine(Dir, "clusters");   // downloaded cluster mock-ups, and your mock-ups of them
        static string FilePath => Path.Combine(Dir, "app.json");

        public static AppState Load()
        {
            try { if (File.Exists(FilePath)) return new JavaScriptSerializer().Deserialize<AppState>(File.ReadAllText(FilePath)) ?? new AppState(); }
            catch { }
            return new AppState();
        }
        public void Save()
        {
            Directory.CreateDirectory(Dir);
            var tmp = FilePath + ".tmp";
            File.WriteAllText(tmp, new JavaScriptSerializer().Serialize(this), new UTF8Encoding(false));
            if (File.Exists(FilePath)) File.Delete(FilePath);
            File.Move(tmp, FilePath);
        }

        // A board's folder under copies: "hub", "screen-Left", "gauge-AC276EB0D588"
        public static string CopyKey(string kind, string name, string mac)
        {
            var raw = kind == "hub" ? "hub" : kind + "-" + (kind == "gauge" ? (mac ?? "").Replace(":", "") : name ?? "");
            var sb = new StringBuilder();
            foreach (var ch in raw) sb.Append(char.IsLetterOrDigit(ch) || ch == '-' ? ch : '_');
            return sb.ToString();
        }

        // Remember a board seen on the network (same kind and name, or same MAC, is the same board)
        public void Seen(string kind, string name, string ip, string mac, string board, int build)
        {
            var b = Boards.FirstOrDefault(x => x.Kind == kind && (kind == "hub" || (mac != null && mac.Length > 0 && x.Mac == mac) || x.Name == name));
            if (b == null) Boards.Add(b = new SavedBoard { Kind = kind });
            b.Name = name; if (!string.IsNullOrEmpty(ip) && ip != "via hub") b.Ip = ip; if (!string.IsNullOrEmpty(mac)) b.Mac = mac;
            if (!string.IsNullOrEmpty(board)) b.Board = board; if (build > 0) b.Build = build;
            b.LastSeen = DateTime.Now.ToString("s");
        }
    }
}
