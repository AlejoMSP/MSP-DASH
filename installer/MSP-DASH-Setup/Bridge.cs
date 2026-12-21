// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Bridge.cs - what the app's pages ask the PC to do (1a). A page sends {id, op, args} with chrome.webview.postMessage
// and gets {id, ok, data} or {id, ok: false, error} back; the Live stream comes as {event: "live", ...}.
//   state            version, home WiFi, the boards it remembers, the copies it holds
//   scan             find the boards on the network (as the Flash page does) and remember them
//   ping             which remembered boards answer now, and their build
//   http             a request to a board (ip, path, method, body, headers): status and text
//   pull / diff / push   the app's copy of a board's settings (see Pull, Diff, Push)
//   live             start / stop the hub's signal stream (hub 95: "MSPLIVE?" on UDP 47474)
//   settings         save the home WiFi name;  ssid: the WiFi this PC is on
//   flash, setup, folder   open the Flash page, the setup wizard, the copies folder
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows;
using Microsoft.Web.WebView2.Core;

namespace MspDashSetup
{
    public class Bridge : IDisposable
    {
        readonly AppWindow _win; readonly CoreWebView2 _core; readonly AppState _st;
        readonly JavaScriptSerializer _js = new JavaScriptSerializer { MaxJsonLength = int.MaxValue };
        static readonly HttpClient Http = new HttpClient { Timeout = Timeout.InfiniteTimeSpan };
        readonly object _saveLock = new object();

        public Bridge(AppWindow win, CoreWebView2 core, AppState st) { _win = win; _core = core; _st = st; }

        void Post(object o) { var j = _js.Serialize(o); _win.Dispatcher.BeginInvoke(new Action(() => { try { _core.PostWebMessageAsJson(j); } catch { } })); }
        void Save() { lock (_saveLock) { try { _st.Save(); } catch { } } }
        static string S(Dictionary<string, object> d, string k) => d != null && d.TryGetValue(k, out var v) && v != null ? v.ToString() : "";

        public async void OnMessage(string json)
        {
            Dictionary<string, object> m;
            try { m = _js.Deserialize<Dictionary<string, object>>(json); } catch { return; }
            var id = m.TryGetValue("id", out var i) ? i : null;
            var a = m.TryGetValue("args", out var ao) ? ao as Dictionary<string, object> ?? new Dictionary<string, object>() : new Dictionary<string, object>();
            try
            {
                object data = await Run(S(m, "op"), a);
                Post(new Dictionary<string, object> { { "id", id }, { "ok", true }, { "data", data } });
            }
            catch (Exception ex) { Post(new Dictionary<string, object> { { "id", id }, { "ok", false }, { "error", ex.Message } }); }
        }

        async Task<object> Run(string op, Dictionary<string, object> a)
        {
            switch (op)
            {
                case "state": return StateObj();
                case "scan": await Scan(); return StateObj();
                case "ping": return await Ping();
                case "http": return await HttpOp(a);
                case "pull": return await Pull(S(a, "key"));
                case "diff": return await Diff(S(a, "key"));
                case "push": return await Push(S(a, "key"));
                case "fwlatest": return await FwLatest(S(a, "fresh") == "True");
                case "copyput": return CopyPut(S(a, "key"), S(a, "text"));
                case "live": if (S(a, "on") == "True") StartLive(); else StopLive(); return true;
                case "sim": return await Sim(S(a, "cmd"), S(a, "mode"));
                case "game": return await Game(a);
                case "clusters": return await Clusters();
                case "clget": return await ClusterGet(Id(a));
                case "cldel": Directory.Delete(Path.Combine(AppState.ClustersDir, Id(a)), true); return await Clusters(false);
                case "clsave":   // the mock-up (which page / readout / lamp in which hole) or your hole edits
                {
                    var file = S(a, "file") == "holes" ? "holes.json" : "mock.json";
                    var d = Path.Combine(AppState.ClustersDir, Id(a));
                    if (!Directory.Exists(d)) throw new Exception("Download that cluster first.");
                    var f = Path.Combine(d, file);
                    if (S(a, "data").Length == 0) { if (File.Exists(f)) File.Delete(f); } else File.WriteAllText(f, S(a, "data"));
                    return true;
                }
                case "cladd": return await ClusterAdd(Id(a), S(a, "json"), S(a, "png"));
                case "clshare": return ClusterShare(Id(a));
                case "savepng": return SavePng(S(a, "name"), S(a, "data"));
                case "ssid": return await Task.Run(() => AppUpdate.CurrentSsid());
                case "settings":
                    if (a.ContainsKey("homeSsid")) _st.HomeSsid = S(a, "homeSsid").Trim();
                    if (a.ContainsKey("channel") && (S(a, "channel") == "stable" || S(a, "channel") == "nightly" || S(a, "channel") == "test")) { _st.Channel = S(a, "channel"); _win.Recheck(); }
                    Save(); return StateObj();
                case "flash": _win.Dispatcher.Invoke(() => { var w = new MainWindow(); w.OpenFlash(); w.Show(); }); return true;
                case "setup": _win.Dispatcher.Invoke(() => new MainWindow().Show()); return true;
                case "folder": Directory.CreateDirectory(AppState.CopiesDir); Process.Start(new ProcessStartInfo(AppState.CopiesDir) { UseShellExecute = true }); return true;
                case "forget": _st.Boards.RemoveAll(b => AppState.CopyKey(b.Kind, b.Name, b.Mac) == S(a, "key")); Save(); return StateObj();
            }
            throw new Exception("unknown request " + op);
        }

        object StateObj() => new Dictionary<string, object>
        {
            { "version", Install.MyTag }, { "pretty", Install.Pretty(Install.MyTag) }, { "homeSsid", _st.HomeSsid ?? "" }, { "channel", _st.ChannelOrDefault },
            { "boards", _st.Boards.Select(b => new Dictionary<string, object> {
                { "key", AppState.CopyKey(b.Kind, b.Name, b.Mac) }, { "kind", b.Kind }, { "name", b.Name }, { "ip", b.Ip ?? "" }, { "mac", b.Mac ?? "" },
                { "board", b.Board ?? "" }, { "build", b.Build }, { "lastSeen", b.LastSeen ?? "" }, { "copy", CopyInfo(AppState.CopyKey(b.Kind, b.Name, b.Mac)) } }).ToList() },
        };
        static object CopyInfo(string key)
        {
            var f = Path.Combine(AppState.CopiesDir, key, "backup.txt");
            if (!File.Exists(f)) return null;
            var d = Path.Combine(AppState.CopiesDir, key);
            var pulled = Path.Combine(d, "pulled.stamp"); var edited = Path.Combine(d, "edited.stamp");
            return new Dictionary<string, object> { { "pulled", File.GetLastWriteTime(File.Exists(pulled) ? pulled : f).ToString("s") },
                { "edited", File.Exists(edited) ? File.GetLastWriteTime(edited).ToString("s") : "" }, { "hw", File.Exists(Path.Combine(d, "hw.json")) },
                { "gauges", File.Exists(Path.Combine(d, "gauges.json")) }, { "page", File.Exists(Path.Combine(d, "gauges.html")) } };
        }

        // ---- the network ----
        static async Task<(int, string)> Req(string method, string url, string body, Dictionary<string, string> headers, int seconds)
        {
            using (var c = new CancellationTokenSource(TimeSpan.FromSeconds(seconds)))
            using (var rq = new HttpRequestMessage(new HttpMethod(method), url))
            {
                if (body != null)
                {
                    rq.Content = new StringContent(body, Encoding.UTF8);
                    rq.Content.Headers.ContentType = new System.Net.Http.Headers.MediaTypeHeaderValue(headers != null && headers.TryGetValue("Content-Type", out var ct) ? ct : "text/plain");   // no "; charset": the boards' parsers want the bare type
                }
                if (headers != null) foreach (var h in headers) if (h.Key != "Content-Type") rq.Headers.TryAddWithoutValidation(h.Key, h.Value);
                rq.Headers.ConnectionClose = true;   // the hub's web server answers one at a time
                using (var r = await Http.SendAsync(rq, c.Token)) return ((int)r.StatusCode, await r.Content.ReadAsStringAsync());
            }
        }
        async Task<object> HttpOp(Dictionary<string, object> a)
        {
            var ip = S(a, "ip"); var path = S(a, "path");
            if (ip.Length == 0 || !path.StartsWith("/")) throw new Exception("bad request");
            var hdr = new Dictionary<string, string>();
            if (a.TryGetValue("headers", out var ho) && ho is Dictionary<string, object> hd) foreach (var kv in hd) hdr[kv.Key] = kv.Value?.ToString() ?? "";
            var method = S(a, "method"); if (method.Length == 0) method = "GET";
            var secs = int.TryParse(S(a, "timeout"), out var t) ? t : 4;
            var (code, text) = await Req(method, "http://" + ip + path, a.ContainsKey("body") ? S(a, "body") : null, hdr, secs);
            return new Dictionary<string, object> { { "status", code }, { "text", text } };
        }

        async Task Scan()
        {
            var found = await Task.Run(() => MainWindow.UdpAsk(2000));
            var hub = found.FirstOrDefault(f => f.Kind == "hub");
            var hubAddr = hub?.Ip ?? _st.Boards.FirstOrDefault(b => b.Kind == "hub")?.Ip ?? "msp-dash-hub.local";
            try
            {
                var bj = _js.Deserialize<Dictionary<string, object>>((await Req("GET", "http://" + hubAddr + "/boards.json", null, null, 5)).Item2);
                if (hub == null && bj.TryGetValue("hub", out var hob) && hob is Dictionary<string, object> h)
                    found.Add(hub = new FoundBoard { Kind = "hub", Name = "Hub", Ip = S(h, "ip"), Build = MainWindow.Int(h, "build") });
                if (bj.TryGetValue("screens", out var so) && so is ArrayList list)
                    foreach (Dictionary<string, object> sc in list)
                    {
                        var ip = S(sc, "ip");
                        if (ip == "" || ip == "0.0.0.0" || found.Any(f => f.Ip == ip)) continue;
                        found.Add(new FoundBoard { Kind = "screen", Name = S(sc, "name"), Ip = ip, Build = MainWindow.Int(sc, "build") });
                    }
            }
            catch { }
            if (hub != null)
                try
                {
                    var aj = _js.Deserialize<Dictionary<string, object>>((await Req("GET", "http://" + hub.Ip + "/aircore.json", null, null, 5)).Item2);
                    if (aj.TryGetValue("gauges", out var go) && go is ArrayList gl)
                        foreach (Dictionary<string, object> g in gl)
                            if (MainWindow.Int(g, "age") < 5000 && !found.Any(x => x.Kind == "gauge" && x.Mac == S(g, "mac")))
                                found.Add(new FoundBoard { Kind = "gauge", Name = "Gauge driver", Mac = S(g, "mac"), Ip = "via hub", Build = MainWindow.Int(g, "build") });
                }
                catch { }
            foreach (var f in found)
            {
                string board = null;
                if (f.Kind == "screen")
                {
                    board = "s143";
                    try { var fj = _js.Deserialize<Dictionary<string, object>>((await Req("GET", "http://" + f.Ip + "/fw.json", null, null, 3)).Item2); if (S(fj, "board").EndsWith("1.75")) board = "s175"; } catch { }
                }
                _st.Seen(f.Kind, f.Kind == "hub" ? "Hub" : f.Name, f.Ip, f.Mac, board, f.Build);
            }
            Save();
        }

        // Online = answers /fw.json within 2 s (a gauge driver: heard by the hub in the last 5 s)
        async Task<object> Ping()
        {
            var hub = _st.Boards.FirstOrDefault(b => b.Kind == "hub");
            var tasks = _st.Boards.Where(b => b.Kind != "gauge" && !string.IsNullOrEmpty(b.Ip)).Select(async b =>
            {
                try
                {
                    var (code, text) = await Req("GET", "http://" + b.Ip + "/fw.json", null, null, 2);
                    if (code != 200) return (b, false);
                    var j = _js.Deserialize<Dictionary<string, object>>(text);
                    var bld = MainWindow.Int(j, "build"); if (bld > 0) b.Build = bld;
                    b.LastSeen = DateTime.Now.ToString("s");
                    return (b, true);
                }
                catch { return (b, false); }
            }).ToList();
            var res = (await Task.WhenAll(tasks)).ToDictionary(x => AppState.CopyKey(x.Item1.Kind, x.Item1.Name, x.Item1.Mac), x => (object)x.Item2);
            if (hub != null && res.TryGetValue("hub", out var hon) && (bool)hon)
                try
                {
                    var aj = _js.Deserialize<Dictionary<string, object>>((await Req("GET", "http://" + hub.Ip + "/aircore.json", null, null, 3)).Item2);
                    if (aj.TryGetValue("gauges", out var go) && go is ArrayList gl)
                        foreach (Dictionary<string, object> g in gl)
                        {
                            var sb = _st.Boards.FirstOrDefault(b => b.Kind == "gauge" && b.Mac == S(g, "mac"));
                            if (sb == null) continue;
                            bool on = MainWindow.Int(g, "age") < 5000;
                            res[AppState.CopyKey(sb.Kind, sb.Name, sb.Mac)] = on;
                            if (on) { sb.LastSeen = DateTime.Now.ToString("s"); var bld = MainWindow.Int(g, "build"); if (bld > 0) sb.Build = bld; }
                        }
                }
                catch { }
            Save();
            return new Dictionary<string, object> { { "online", res }, { "state", StateObj() } };
        }

        // ---- the app's copy of each board's settings ----
        SavedBoard Board(string key) => _st.Boards.FirstOrDefault(b => AppState.CopyKey(b.Kind, b.Name, b.Mac) == key) ?? throw new Exception("unknown board");
        static string CopyDir(string key) => Path.Combine(AppState.CopiesDir, key);
        static void WriteAtomic(string path, string text)
        {
            File.WriteAllText(path + ".tmp", text, new UTF8Encoding(false));
            if (File.Exists(path)) File.Delete(path);
            File.Move(path + ".tmp", path);
        }

        // Pull: the board's full backup (with its passwords: it stays on this PC), and for a screen its gauges and the
        // gauge editor page (the Live view draws with its code). The copy before is kept as backup.prev.txt.
        async Task<object> Pull(string key)
        {
            var b = Board(key);
            if (b.Kind == "gauge") throw new Exception("The gauge driver's settings live on the hub: Pull the hub.");
            var (code, text) = await Req("GET", "http://" + b.Ip + "/backup.txt?pw=1", null, null, 15);
            if (code != 200 || !text.StartsWith("# msp-dash")) throw new Exception(b.Name + " did not send its settings (" + code + ").");
            var d = CopyDir(key); Directory.CreateDirectory(d);
            var f = Path.Combine(d, "backup.txt");
            if (File.Exists(f)) File.Copy(f, Path.Combine(d, "backup.prev.txt"), true);
            WriteAtomic(f, text);
            File.WriteAllText(Path.Combine(d, "pulled.stamp"), DateTime.Now.ToString("s"));
            if (File.Exists(Path.Combine(d, "edited.stamp"))) File.Delete(Path.Combine(d, "edited.stamp"));
            if (b.Kind == "hub")   // what the hub found at its start (MCP23017 / ADS1115 boards): the Hub pages check pins against it offline
            {
                try { var h = await Req("GET", "http://" + b.Ip + "/inputs.json", null, null, 10); if (h.Item1 == 200) WriteAtomic(Path.Combine(d, "hw.json"), h.Item2); } catch { }   // the copy is in already
            }
            if (b.Kind == "screen")
            {
                var g = await Req("GET", "http://" + b.Ip + "/gauges.json", null, null, 10); if (g.Item1 == 200) WriteAtomic(Path.Combine(d, "gauges.json"), g.Item2);
                var p = await Req("GET", "http://" + b.Ip + "/gauges", null, null, 15); if (p.Item1 == 200) WriteAtomic(Path.Combine(d, "gauges.html"), p.Item2);
            }
            b.LastSeen = DateTime.Now.ToString("s"); Save();
            return StateObj();
        }

        // FwLatest: the newest build of each kind of board on this app's channel (Stable, else Nightly), for the Boards tab.
        // Asked only when the Boards tab says so (on the home network, like the app's own update check).
        async Task<object> FwLatest(bool fresh)
        {
            var src = _st.ChannelOrDefault == "stable" ? "stable" : "nightly";
            string why = "";
            if (!await Task.Run(() => AppUpdate.OnHomeNetwork(_st, out why))) throw new Exception(why.Length > 0 ? why : "not on the home WiFi");
            if (fresh) MainWindow.ForgetManifests();
            var (tag, man) = await MainWindow.Manifest(src);
            var b = MainWindow.BuildsOf(man);
            return new Dictionary<string, object> { { "src", src }, { "tag", tag }, { "hub", b["hub"] }, { "screen", b["screen"] }, { "gauge", b["gauge"] } };
        }

        // CopyPut: the Hub pages' offline edits, written into the copy (Push sends it). Only setting lines and comments.
        object CopyPut(string key, string text)
        {
            var b = Board(key);
            var f = Path.Combine(CopyDir(key), "backup.txt");
            if (!File.Exists(f)) throw new Exception("No copy of " + b.Name + " yet: Pull it first.");
            var lines = text.Replace("\r\n", "\n").Split('\n');
            if (!lines[0].StartsWith("# msp-dash")) throw new Exception("That is not a settings copy.");
            foreach (var l in lines) if (l.Length > 0 && !l.StartsWith("#") && !l.StartsWith("n ") && !l.StartsWith("f ")) throw new Exception("Bad line in the copy: " + Shorten(l));
            File.Copy(f, Path.Combine(CopyDir(key), "backup.undo.txt"), true);
            WriteAtomic(f, text);
            File.WriteAllText(Path.Combine(CopyDir(key), "edited.stamp"), DateTime.Now.ToString("s"));
            return StateObj();
        }

        // Diff: the board now against the app's copy, line by line (setting lines are "ns key type value")
        async Task<object> Diff(string key)
        {
            var b = Board(key);
            var f = Path.Combine(CopyDir(key), "backup.txt");
            if (!File.Exists(f)) throw new Exception("No copy of " + b.Name + " yet: Pull it first.");
            var (code, live) = await Req("GET", "http://" + b.Ip + "/backup.txt?pw=1", null, null, 15);
            if (code != 200) throw new Exception(b.Name + " did not answer (" + code + ").");
            Func<string, List<string>> lines = t => t.Replace("\r\n", "\n").Split('\n').Where(l => l.Length > 0 && !l.StartsWith("#")).ToList();
            var mine = lines(File.ReadAllText(f)); var theirs = lines(live);
            var hm = new HashSet<string>(mine); var ht = new HashSet<string>(theirs);
            return new Dictionary<string, object> {
                { "toSet", mine.Where(l => !ht.Contains(l)).Select(Shorten).ToList() },     // what Push would change on the board
                { "onBoard", theirs.Where(l => !hm.Contains(l)).Select(Shorten).ToList() },   // what the board has now instead
            };
        }
        static string Shorten(string l) => l.Length > 140 ? l.Substring(0, 140) + "..." : l;

        // Push: the app's copy back onto the board (it restarts)
        async Task<object> Push(string key)
        {
            var b = Board(key);
            var f = Path.Combine(CopyDir(key), "backup.txt");
            if (!File.Exists(f)) throw new Exception("No copy of " + b.Name + " yet: Pull it first.");
            var hdr = new Dictionary<string, string> { { "X-MSP", "1" }, { "Content-Type", "text/plain" } };
            var (code, text) = await Req("POST", "http://" + b.Ip + "/restore", File.ReadAllText(f), hdr, 30);
            if (code != 200) throw new Exception(text.Length > 0 ? text : "The board said " + code);
            var ed = Path.Combine(CopyDir(key), "edited.stamp"); if (File.Exists(ed)) File.Delete(ed);   // the board has the copy now
            return text;
        }

        // ---- Live: the hub's signal packets (LinkPacket, link_packets.h), passed on to the page at most 30 times a second ----
        UdpClient _udp; CancellationTokenSource _liveStop;
        void StartLive()
        {
            if (_udp != null) return;
            var hub = _st.Boards.FirstOrDefault(b => b.Kind == "hub" && !string.IsNullOrEmpty(b.Ip));
            if (hub == null) throw new Exception("No hub yet: Scan first.");
            _udp = new UdpClient(0); _liveStop = new CancellationTokenSource();
            var u = _udp; var stop = _liveStop.Token; var hubEp = new IPEndPoint(IPAddress.Parse(hub.Ip), 47474);
            var ask = Encoding.ASCII.GetBytes("MSPLIVE?");
            Task.Run(async () => { while (!stop.IsCancellationRequested) { try { u.Send(ask, ask.Length, hubEp); } catch { } await Task.Delay(2000); } });
            Task.Run(async () =>
            {
                var last = DateTime.MinValue; int packets = 0; var rateFrom = DateTime.Now; double rate = 0;
                while (!stop.IsCancellationRequested)
                {
                    UdpReceiveResult r;
                    try { r = await u.ReceiveAsync(); } catch { break; }
                    var p = r.Buffer;
                    if (p.Length < 16 || BitConverter.ToUInt32(p, 0) != 0x4D534431u) continue;   // "MSD1"
                    packets++;
                    if ((DateTime.Now - rateFrom).TotalSeconds >= 1) { rate = packets / (DateTime.Now - rateFrom).TotalSeconds; packets = 0; rateFrom = DateTime.Now; }
                    if ((DateTime.Now - last).TotalMilliseconds < 33) continue;
                    last = DateTime.Now;
                    int count = BitConverter.ToUInt16(p, 6) & 0x7FFF; ulong mask = BitConverter.ToUInt64(p, 8);
                    var vals = new Dictionary<string, object>();
                    for (int s = 1; s < count && s < 64 && 16 + 4 * s + 4 <= p.Length; s++)
                        if ((mask & (1UL << s)) != 0) { var v = BitConverter.ToSingle(p, 16 + 4 * s); if (!float.IsNaN(v) && !float.IsInfinity(v)) vals[s.ToString()] = v; }
                    Post(new Dictionary<string, object> { { "event", "live" }, { "seq", BitConverter.ToUInt16(p, 4) }, { "sim", (mask & 1UL) != 0 }, { "rate", Math.Round(rate) }, { "v", vals } });
                }
            });
        }
        void StopLive() { try { _liveStop?.Cancel(); _udp?.Close(); } catch { } _udp = null; _liveStop = null; }

        // ---- the hub's simulator, run until stopped (hub 97): a keep-alive every 30 s while the app is open; the hub
        // switches it off 2 minutes after the last one, so closing the app (or a crash, or leaving WiFi) ends it ----
        string _simIp; CancellationTokenSource _simKeep;
        string HubIp()
        {
            var hub = _st.Boards.FirstOrDefault(b => b.Kind == "hub" && !string.IsNullOrEmpty(b.Ip));
            if (hub == null) throw new Exception("No hub yet: Scan first.");
            return hub.Ip;
        }
        async Task<object> Sim(string cmd, string mode)
        {
            if (cmd == "state")
            {
                var ip = _simIp ?? HubIp();
                var (c0, t0) = await Req("GET", "http://" + ip + "/sim.json", null, new Dictionary<string, string>(), 3);
                return new Dictionary<string, object> { { "status", c0 }, { "text", t0 }, { "keeping", _simKeep != null }, { "hubBuild", _st.Boards.FirstOrDefault(b => b.Kind == "hub")?.Build ?? 0 } };
            }
            if (cmd == "stop")
            {
                StopKeep();
                var (c1, t1) = await Req("POST", "http://" + HubIp() + "/sim?cmd=stop&by=app", "", new Dictionary<string, string>(), 4);
                if (c1 != 200) throw new Exception(t1.Length > 0 ? t1 : "The hub said " + c1);
                return true;
            }
            if (cmd != "start") throw new Exception("bad request");
            var hubIp = HubIp();
            var (c, t) = await Req("POST", "http://" + hubIp + "/sim?cmd=start&mode=" + (mode == "manual" ? "manual" : "demo"), "", new Dictionary<string, string>(), 4);
            if (c != 200) throw new Exception(t.Length > 0 ? t : "The hub said " + c);
            var (k, kt) = await Req("POST", "http://" + hubIp + "/sim?cmd=keep", "", new Dictionary<string, string>(), 4);
            if (k != 200) return new Dictionary<string, object> { { "keeping", false }, { "note", "Started, but this hub stops it after 10 minutes: flash hub 97 to run it until you stop it." } };
            StopKeep();
            _simIp = hubIp; _simKeep = new CancellationTokenSource();
            var stop = _simKeep.Token;
            _ = Task.Run(async () =>
            {
                int misses = 0;
                while (!stop.IsCancellationRequested)
                {
                    try { await Task.Delay(30000, stop); } catch { break; }
                    int kc; string ktext;
                    try { (kc, ktext) = await Req("POST", "http://" + hubIp + "/sim?cmd=keep", "", new Dictionary<string, string>(), 4); }
                    catch { kc = 0; ktext = ""; }
                    if (stop.IsCancellationRequested) break;
                    if (kc == 200) { misses = 0; continue; }
                    if (kc == 409 || ++misses >= 4)   // stopped on the hub (real CAN data, the web page), or 2 minutes unreachable
                    {
                        Post(new Dictionary<string, object> { { "event", "sim" }, { "on", false }, { "reason", kc == 409 ? ktext : "the hub stopped answering" } });
                        break;
                    }
                }
            });
            return new Dictionary<string, object> { { "keeping", true } };
        }
        void StopKeep() { try { _simKeep?.Cancel(); } catch { } _simKeep = null; }

        // ---- Car Dash: the hub's game data (Forza / F1 telemetry, game_data.h) ----
        async Task<object> Game(Dictionary<string, object> a)
        {
            var ip = HubIp();
            string path = "/game.json";
            if (a.ContainsKey("on")) path = "/game/set?on=" + (S(a, "on") == "True" ? "1" : "0") + (a.ContainsKey("port") ? "&port=" + Uri.EscapeDataString(S(a, "port")) : "");
            var (c, t) = await Req("GET", "http://" + ip + path, null, new Dictionary<string, string>(), 4);
            if (c != 200) throw new Exception(t.Length > 0 ? t : "The hub said " + c);
            if (path != "/game.json") (c, t) = await Req("GET", "http://" + ip + "/game.json", null, new Dictionary<string, string>(), 4);
            return t;
        }

        // ---- cluster mock-ups: the list in the repo's clusters/index.json, downloaded on request into %APPDATA% ----
        static readonly string[] ClusterSources = { "https://raw.githubusercontent.com/AlejoMSP/MSP-DASH/main/clusters/",
                                                    "https://raw.githubusercontent.com/AlejoMSP/MSP-DASH/claude/project-thread-fv3sm1/clusters/" };
        static string Id(Dictionary<string, object> a)
        {
            var id = S(a, "id");
            if (id.Length == 0 || id.Length > 64 || id.Any(c => !(char.IsLetterOrDigit(c) || c == '-' || c == '_'))) throw new Exception("bad cluster id");
            return id;
        }
        List<Dictionary<string, object>> _remote;
        string _remoteBase;
        async Task<object> Clusters(bool fetch = true)
        {
            if (fetch && _remote == null)
                foreach (var b in ClusterSources)
                {
                    try
                    {
                        var (c, t) = await Req("GET", b + "index.json", null, null, 8);
                        if (c != 200) continue;
                        _remote = ((IEnumerable)_js.DeserializeObject(t)).Cast<Dictionary<string, object>>().ToList(); _remoteBase = b; break;   // a top-level array comes back as object[]
                    }
                    catch { }
                }
            var local = new List<object>();
            if (Directory.Exists(AppState.ClustersDir))
                foreach (var d in Directory.GetDirectories(AppState.ClustersDir))
                {
                    var j = Path.Combine(d, "cluster.json");
                    if (!File.Exists(j)) continue;
                    string name = Path.GetFileName(d);
                    try { name = S((Dictionary<string, object>)_js.DeserializeObject(File.ReadAllText(j)), "name"); } catch { }
                    local.Add(new Dictionary<string, object> { { "id", Path.GetFileName(d) }, { "name", name },
                        { "edited", File.Exists(Path.Combine(d, "holes.json")) }, { "mock", File.Exists(Path.Combine(d, "mock.json")) ? File.ReadAllText(Path.Combine(d, "mock.json")) : "" },
                        { "holes", File.Exists(Path.Combine(d, "holes.json")) ? File.ReadAllText(Path.Combine(d, "holes.json")) : "" } });
                }
            return new Dictionary<string, object> { { "remote", (object)_remote ?? new List<object>() }, { "online", _remote != null }, { "local", local } };
        }
        async Task<object> ClusterGet(string id)
        {
            if (_remote == null) await Clusters();
            if (_remoteBase == null) throw new Exception("GitHub could not be reached: the cluster list is not available.");
            var d = Path.Combine(AppState.ClustersDir, id); Directory.CreateDirectory(d);
            foreach (var f in new[] { "cluster.json", "cluster.png" })
            {
                using (var r = await Http.GetAsync(_remoteBase + id + "/" + f))
                {
                    if (!r.IsSuccessStatusCode) throw new Exception(id + "/" + f + ": GitHub said " + (int)r.StatusCode);
                    File.WriteAllBytes(Path.Combine(d, f), await r.Content.ReadAsByteArrayAsync());
                }
            }
            return await Clusters(false);
        }
        // Add cluster (Live > Cluster): a bezel picture of yours with the holes the app found; kept on this PC like a download
        async Task<object> ClusterAdd(string id, string json, string png)
        {
            var i = png.IndexOf("base64,"); if (i < 0) throw new Exception("bad picture");
            var j = _js.DeserializeObject(json) as Dictionary<string, object>;
            if (j == null || !j.ContainsKey("holes")) throw new Exception("bad cluster");
            var d = Path.Combine(AppState.ClustersDir, id); Directory.CreateDirectory(d);
            File.WriteAllBytes(Path.Combine(d, "cluster.png"), Convert.FromBase64String(png.Substring(i + 7)));
            File.WriteAllText(Path.Combine(d, "cluster.json"), json);
            foreach (var f in new[] { "holes.json", "mock.json" }) { var p = Path.Combine(d, f); if (File.Exists(p)) File.Delete(p); }
            return await Clusters(false);
        }
        // Share: the cluster as the repo keeps it (clusters/<id>/cluster.png + cluster.json, your hole edits included) in
        // Documents\MSP-DASH clusters, and that folder opened, to send in or add to the repo's clusters folder
        object ClusterShare(string id)
        {
            var src = Path.Combine(AppState.ClustersDir, id);
            if (!File.Exists(Path.Combine(src, "cluster.json"))) throw new Exception("That cluster is not on this PC.");
            var dst = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "MSP-DASH clusters", id);
            Directory.CreateDirectory(dst);
            File.Copy(Path.Combine(src, "cluster.png"), Path.Combine(dst, "cluster.png"), true);
            var j = (Dictionary<string, object>)_js.DeserializeObject(File.ReadAllText(Path.Combine(src, "cluster.json")));
            var edits = Path.Combine(src, "holes.json");
            if (File.Exists(edits)) j["holes"] = _js.DeserializeObject(File.ReadAllText(edits));
            File.WriteAllText(Path.Combine(dst, "cluster.json"), _js.Serialize(j));
            Process.Start(new ProcessStartInfo(dst) { UseShellExecute = true });
            return dst;
        }
        // Export: a picture of the mock-up (the page draws it into a canvas and hands over the PNG)
        object SavePng(string name, string dataUrl)
        {
            var i = dataUrl.IndexOf("base64,"); if (i < 0) throw new Exception("bad picture");
            var bytes = Convert.FromBase64String(dataUrl.Substring(i + 7));
            string path = null;
            _win.Dispatcher.Invoke(() =>
            {
                var dlg = new Microsoft.Win32.SaveFileDialog { FileName = (name.Length > 0 ? name : "cluster") + ".png", Filter = "PNG picture|*.png", InitialDirectory = Environment.GetFolderPath(Environment.SpecialFolder.MyPictures) };
                if (dlg.ShowDialog(_win) == true) path = dlg.FileName;
            });
            if (path == null) return "";
            File.WriteAllBytes(path, bytes);
            return path;
        }

        public void Dispose()
        {
            StopLive();
            if (_simKeep != null)   // the app is closing: stop the simulator now instead of 2 minutes from now
            {
                StopKeep();
                var ip = _simIp;   // off the UI thread: Req's await would wait for this (closing) window's thread
                try { Task.Run(() => Req("POST", "http://" + ip + "/sim?cmd=stop&by=app", "", new Dictionary<string, string>(), 2)).Wait(2500); } catch { }
            }
        }
    }
}
