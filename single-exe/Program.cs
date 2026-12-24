// The one-file Forge CAD for Windows. It carries the whole native app inside, unpacks it once per
// version to %LOCALAPPDATA%\ForgeCAD\native\<build>, and starts it from there.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Text;
using System.Threading;
using System.Windows.Forms;

namespace ForgeCAD
{
    internal static class Program
    {
        private const string App = "ForgeCAD.exe";

        [STAThread]
        private static int Main(string[] args)
        {
            try
            {
                string root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "ForgeCAD", "native");
                string build;
                using (var r = new StreamReader(Resource("build.txt"))) build = r.ReadToEnd().Trim();
                string dir = Path.Combine(root, build);
                // two quick double-clicks must not unpack over each other
                using (var one = new Mutex(false, "ForgeCAD-unpack"))
                {
                    try { one.WaitOne(); } catch (AbandonedMutexException) { }
                    try
                    {
                        if (!Complete(dir)) UnpackWithWindow(root, dir);
                        RemoveOldVersions(root, build);
                    }
                    finally { one.ReleaseMutex(); }
                }
                Process.Start(new ProcessStartInfo(Path.Combine(dir, App), Quote(args)) { UseShellExecute = false, WorkingDirectory = Environment.CurrentDirectory });
                return 0;
            }
            catch (Exception e)
            {
                MessageBox.Show("Forge CAD could not start.\n\n" + e.Message, "Forge CAD", MessageBoxButtons.OK, MessageBoxIcon.Error);
                return 1;
            }
        }

        private static Stream Resource(string name)
        {
            return Assembly.GetExecutingAssembly().GetManifestResourceStream(name) ?? throw new IOException("This copy of ForgeCAD.exe is damaged. Please download it again.");
        }

        // Every file there with the right size? If something is missing, it is all unpacked again.
        private static bool Complete(string dir)
        {
            if (!File.Exists(Path.Combine(dir, App))) return false;
            using (var zip = new ZipArchive(Resource("app.zip"), ZipArchiveMode.Read))
                foreach (var e in zip.Entries)
                {
                    if (e.Name.Length == 0) continue;
                    var f = new FileInfo(Target(dir, e));
                    if (!f.Exists || f.Length != e.Length) return false;
                }
            return true;
        }

        private static string Target(string dir, ZipArchiveEntry e)
        {
            string p = Path.GetFullPath(Path.Combine(dir, e.FullName.Replace('/', Path.DirectorySeparatorChar)));
            if (!p.StartsWith(Path.GetFullPath(dir) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) throw new IOException("Unexpected file name inside the program.");
            return p;
        }

        private static void Unpack(string root, string dir, Action<int> progress)
        {
            Directory.CreateDirectory(root);
            string temp = dir + ".new";
            if (Directory.Exists(temp)) Directory.Delete(temp, true);
            using (var zip = new ZipArchive(Resource("app.zip"), ZipArchiveMode.Read))
            {
                long all = 0, done = 0;
                foreach (var e in zip.Entries) all += e.Length;
                var buffer = new byte[1 << 18];
                foreach (var e in zip.Entries)
                {
                    if (e.Name.Length == 0) continue;
                    string p = Target(temp, e);
                    Directory.CreateDirectory(Path.GetDirectoryName(p));
                    using (var from = e.Open())
                    using (var to = File.Create(p))
                    {
                        int n;
                        while ((n = from.Read(buffer, 0, buffer.Length)) > 0)
                        {
                            to.Write(buffer, 0, n);
                            done += n;
                            progress((int)(done * 100 / Math.Max(1, all)));
                        }
                    }
                }
            }
            // an incomplete copy is moved away first; this fails cleanly if it is still running
            if (Directory.Exists(dir)) Remove(dir);
            // virus scanners can hold fresh files for a moment
            for (int i = 0; ; i++)
            {
                try { Directory.Move(temp, dir); return; }
                catch (IOException) when (i < 40) { Thread.Sleep(250); }
                catch (UnauthorizedAccessException) when (i < 40) { Thread.Sleep(250); }
            }
        }

        private static void Remove(string dir)
        {
            // renaming fails while a program inside is running, so a running copy is never half deleted
            string gone = dir + ".old";
            if (Directory.Exists(gone)) Directory.Delete(gone, true);
            Directory.Move(dir, gone);
            Directory.Delete(gone, true);
        }

        private static void RemoveOldVersions(string root, string build)
        {
            foreach (string d in Directory.GetDirectories(root))
            {
                if (Path.GetFileName(d) == build) continue;
                try { if (d.EndsWith(".old")) Directory.Delete(d, true); else Remove(d); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }

        private static void UnpackWithWindow(string root, string dir)
        {
            Exception error = null;
            Application.EnableVisualStyles();
            float k;
            using (var g = Graphics.FromHwnd(IntPtr.Zero)) k = g.DpiX / 96f;
            Func<int, int> px = v => (int)(v * k);
            using (var w = new Form
            {
                Text = "Forge CAD", FormBorderStyle = FormBorderStyle.FixedDialog, ControlBox = false, StartPosition = FormStartPosition.CenterScreen,
                AutoScaleMode = AutoScaleMode.None, ClientSize = new Size(px(360), px(96)), BackColor = Color.FromArgb(32, 37, 43), ForeColor = Color.White
            })
            {
                try { w.Icon = new Icon(Resource("ForgeCAD.ico")); } catch { }  // only decoration
                var label = new Label { Text = "Getting Forge CAD ready (first start only)...", Location = new Point(px(20), px(20)), Size = new Size(px(320), px(24)) };
                var bar = new ProgressBar { Location = new Point(px(20), px(52)), Size = new Size(px(320), px(16)) };
                w.Controls.Add(label);
                w.Controls.Add(bar);
                int percent = 0;
                bool finished = false;
                var tick = new System.Windows.Forms.Timer { Interval = 60 };
                tick.Tick += (s, e) => { bar.Value = Math.Min(100, Volatile.Read(ref percent)); if (Volatile.Read(ref finished)) { tick.Stop(); w.Close(); } };
                w.Shown += (s, e) =>
                {
                    tick.Start();
                    new Thread(() =>
                    {
                        try { Unpack(root, dir, p => Volatile.Write(ref percent, p)); }
                        catch (Exception x) { error = x; }
                        Volatile.Write(ref finished, true);
                    }) { IsBackground = true }.Start();
                };
                w.ShowDialog();
            }
            if (error != null) throw new IOException(error.Message, error);
        }

        // Windows command line quoting, so files opened with Forge CAD reach it unchanged
        private static string Quote(IEnumerable<string> args)
        {
            var sb = new StringBuilder();
            foreach (string a in args)
            {
                if (sb.Length > 0) sb.Append(' ');
                sb.Append('"');
                int slashes = 0;
                foreach (char c in a)
                {
                    if (c == '\\') { slashes++; continue; }
                    sb.Append('\\', c == '"' ? slashes * 2 + 1 : slashes).Append(c);
                    slashes = 0;
                }
                sb.Append('\\', slashes * 2).Append('"');
            }
            return sb.ToString();
        }
    }
}
