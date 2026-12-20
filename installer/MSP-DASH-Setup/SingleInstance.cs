// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// SingleInstance.cs - one MSP-DASH app at a time (1a.3). The running app holds a named mutex and listens on two named
// events: "show" (another start of the app: bring this window to the front) and "quit" (a newer exe asked to update
// it: close, so the exe in Program Files can be replaced). Names are per Windows session ("Local\").
using System;
using System.Threading;
using System.Windows;

namespace MspDashSetup
{
    public static class SingleInstance
    {
        const string MutexName = @"Local\MSP-DASH-app";
        const string ShowName = @"Local\MSP-DASH-app-show";
        const string QuitName = @"Local\MSP-DASH-app-quit";
        static Mutex _mutex;
        static EventWaitHandle _show, _quit;

        // Take the "app is running" mutex. waitMs: how long to wait for an old copy to finish closing (after an update).
        public static bool TryTake(int waitMs)
        {
            var m = new Mutex(false, MutexName);
            bool got;
            try { got = m.WaitOne(waitMs); }
            catch (AbandonedMutexException) { got = true; }   // the old copy was killed: the mutex is ours anyway
            if (!got) { m.Dispose(); return false; }
            _mutex = m;
            return true;
        }

        // Is an app holding the mutex right now (without taking it)
        public static bool OtherRunning()
        {
            using (var m = new Mutex(false, MutexName))
            {
                bool got;
                try { got = m.WaitOne(0); } catch (AbandonedMutexException) { got = true; }
                if (got) { m.ReleaseMutex(); return false; }
                return true;
            }
        }

        // The running app: wait for "show" / "quit" from other starts
        public static void Listen(Application app)
        {
            _show = new EventWaitHandle(false, EventResetMode.AutoReset, ShowName);
            _quit = new EventWaitHandle(false, EventResetMode.AutoReset, QuitName);
            var t = new Thread(() =>
            {
                var hs = new WaitHandle[] { _show, _quit };
                while (true)
                {
                    int i = WaitHandle.WaitAny(hs);
                    if (i == 0) app.Dispatcher.BeginInvoke(new Action(() => Front(app)));
                    else { app.Dispatcher.BeginInvoke(new Action(() => app.Shutdown())); return; }
                }
            }) { IsBackground = true, Name = "single-instance" };
            t.Start();
        }
        static void Front(Application app)
        {
            Window w = null;
            foreach (Window x in app.Windows) if (x.IsVisible) w = x;   // the newest visible one: an open dialog before its owner
            if (w == null) w = app.MainWindow;
            if (w == null) return;
            if (w.WindowState == WindowState.Minimized) w.WindowState = WindowState.Normal;
            w.Show(); w.Activate();
            w.Topmost = true; w.Topmost = false;   // Windows does not let a background process take focus: this flashes it to the top
            w.Focus();
        }

        // Another start: ask the running app to come to the front
        public static void SignalShow() { try { using (var e = EventWaitHandle.OpenExisting(ShowName)) e.Set(); } catch { } }

        // A newer exe: ask the running app to close and wait until it has (true = closed)
        public static bool AskQuitAndWait(int waitMs)
        {
            try { using (var e = EventWaitHandle.OpenExisting(QuitName)) e.Set(); } catch { return !OtherRunning(); }
            var end = DateTime.Now.AddMilliseconds(waitMs);
            while (DateTime.Now < end) { if (!OtherRunning()) return true; Thread.Sleep(200); }
            return false;
        }
    }
}
