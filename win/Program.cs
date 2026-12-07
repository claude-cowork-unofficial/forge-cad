// Forge CAD desktop host: a small Windows app that shows the Forge CAD web app in a
// WebView2 window, serves its files from disk, and gives it native Save dialogs.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows.Forms;

namespace ForgeCAD
{
    internal static class Program
    {
        internal static string BaseDir;
        internal static string WebDir;
        internal static string NativeDir;

        [STAThread]
        private static void Main()
        {
            AppDomain.CurrentDomain.AssemblyResolve += ResolveEmbedded;
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            try
            {
                Unpack();
            }
            catch (Exception ex)
            {
                MessageBox.Show("Forge CAD could not unpack its files:\n\n" + ex.Message, "Forge CAD", MessageBoxButtons.OK, MessageBoxIcon.Error);
                return;
            }
            Run();
        }

        // keep WebView2 types out of Main so AssemblyResolve is hooked before they load
        [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
        private static void Run() { Application.Run(new MainForm()); }

        private static Assembly ResolveEmbedded(object sender, ResolveEventArgs args)
        {
            string name = new AssemblyName(args.Name).Name + ".dll";
            using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream("lib/" + name))
            {
                if (s == null) return null;
                byte[] data = new byte[s.Length];
                int read = 0;
                while (read < data.Length) read += s.Read(data, read, data.Length - read);
                return Assembly.Load(data);
            }
        }

        private static void Unpack()
        {
            Assembly asm = Assembly.GetExecutingAssembly();
            string stamp = File.GetLastWriteTimeUtc(asm.Location).Ticks.ToString("x") + "-" + new FileInfo(asm.Location).Length.ToString("x");
            BaseDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "ForgeCAD");
            WebDir = Path.Combine(BaseDir, "app", stamp, "web");
            string arch = RuntimeInformation.ProcessArchitecture == Architecture.Arm64 ? "arm64" : Environment.Is64BitProcess ? "x64" : "x86";
            NativeDir = Path.Combine(BaseDir, "app", stamp, "native");
            string done = Path.Combine(BaseDir, "app", stamp, ".ok");
            if (File.Exists(done)) return;
            Directory.CreateDirectory(WebDir);
            Directory.CreateDirectory(NativeDir);
            foreach (string res in asm.GetManifestResourceNames())
            {
                string target = null;
                if (res.StartsWith("web/")) target = Path.Combine(WebDir, res.Substring(4));
                else if (res == "native/" + arch + "/WebView2Loader.dll") target = Path.Combine(NativeDir, "WebView2Loader.dll");
                if (target == null) continue;
                using (Stream s = asm.GetManifestResourceStream(res))
                using (FileStream f = File.Create(target)) s.CopyTo(f);
            }
            File.WriteAllText(done, DateTime.UtcNow.ToString("o"));
            // tidy up older unpacked versions
            try
            {
                foreach (string d in Directory.GetDirectories(Path.Combine(BaseDir, "app")))
                    if (!d.EndsWith(stamp)) Directory.Delete(d, true);
            }
            catch { /* an older copy may still be in use; it is removed next time */ }
        }
    }

    internal sealed class MainForm : Form
    {
        private Microsoft.Web.WebView2.WinForms.WebView2 web;
        private readonly JavaScriptSerializer json = new JavaScriptSerializer { MaxJsonLength = int.MaxValue, RecursionLimit = 64 };
        private const string Host = "forgecad.app";

        public MainForm()
        {
            Text = "Forge CAD";
            try
            {
                using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream("ForgeCAD.ico"))
                    if (s != null) Icon = new Icon(s);
            }
            catch { }
            StartPosition = FormStartPosition.CenterScreen;
            Size = new Size(1400, 900);
            MinimumSize = new Size(900, 600);
            WindowState = FormWindowState.Maximized;
            BackColor = Color.FromArgb(22, 25, 29);
            web = new Microsoft.Web.WebView2.WinForms.WebView2 { Dock = DockStyle.Fill, DefaultBackgroundColor = Color.FromArgb(22, 25, 29) };
            Controls.Add(web);
            Load += async (s, e) => await StartAsync();
        }

        private async Task StartAsync()
        {
            try
            {
                Microsoft.Web.WebView2.Core.CoreWebView2Environment.SetLoaderDllFolderPath(Program.NativeDir);
                string data = Path.Combine(Program.BaseDir, "WebView2");
                var env = await Microsoft.Web.WebView2.Core.CoreWebView2Environment.CreateAsync(null, data);
                await web.EnsureCoreWebView2Async(env);
            }
            catch (Exception ex) when (ex.GetType().Name == "WebView2RuntimeNotFoundException")
            {
                var r = MessageBox.Show("Forge CAD needs the Microsoft Edge WebView2 Runtime, which is missing on this PC.\n\nOpen the Microsoft download page now?", "Forge CAD", MessageBoxButtons.YesNo, MessageBoxIcon.Warning);
                if (r == DialogResult.Yes) OpenLink("https://go.microsoft.com/fwlink/p/?LinkId=2124703");
                Close();
                return;
            }
            catch (Exception ex)
            {
                MessageBox.Show("Forge CAD could not start its window:\n\n" + ex.Message, "Forge CAD", MessageBoxButtons.OK, MessageBoxIcon.Error);
                Close();
                return;
            }
            var core = web.CoreWebView2;
            core.Settings.AreDefaultContextMenusEnabled = false;
            core.Settings.AreBrowserAcceleratorKeysEnabled = false;
            core.Settings.IsZoomControlEnabled = false;
            core.Settings.IsStatusBarEnabled = false;
            core.Settings.AreDevToolsEnabled = false;
            core.SetVirtualHostNameToFolderMapping(Host, Program.WebDir, Microsoft.Web.WebView2.Core.CoreWebView2HostResourceAccessKind.Allow);
            core.WebMessageReceived += OnWebMessage;
            core.NewWindowRequested += (s, e) => { e.Handled = true; OpenLink(e.Uri); };
            core.NavigationStarting += (s, e) =>
            {
                if (!e.Uri.StartsWith("https://" + Host + "/", StringComparison.OrdinalIgnoreCase)) { e.Cancel = true; OpenLink(e.Uri); }
            };
            core.DocumentTitleChanged += (s, e) => { Text = core.DocumentTitle; };
            core.Navigate("https://" + Host + "/index.html");
        }

        private void OnWebMessage(object sender, Microsoft.Web.WebView2.Core.CoreWebView2WebMessageReceivedEventArgs e)
        {
            Dictionary<string, object> m;
            try { m = json.Deserialize<Dictionary<string, object>>(e.WebMessageAsJson); }
            catch { return; }
            if (!m.TryGetValue("cmd", out object cmd)) return;
            object id = m.ContainsKey("id") ? m["id"] : 0;
            if ((string)cmd == "saveFile")
            {
                string name = m.ContainsKey("name") ? Convert.ToString(m["name"]) : "Untitled";
                string kind = m.ContainsKey("kind") ? Convert.ToString(m["kind"]) : "";
                string text = m.ContainsKey("text") ? Convert.ToString(m["text"]) : "";
                // let the click finish before the dialog opens
                BeginInvoke(new Action(() => SaveFile(id, name, kind, text)));
            }
        }

        private void SaveFile(object id, string name, string kind, string text)
        {
            using (var dlg = new SaveFileDialog())
            {
                dlg.FileName = name;
                dlg.OverwritePrompt = true;
                dlg.InitialDirectory = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
                if (kind == "step") { dlg.Filter = "STEP file (*.step)|*.step|All files (*.*)|*.*"; dlg.DefaultExt = "step"; }
                else if (kind == "project") { dlg.Filter = "Forge CAD project (*.forgecad)|*.forgecad|All files (*.*)|*.*"; dlg.DefaultExt = "forgecad"; }
                else dlg.Filter = "All files (*.*)|*.*";
                if (dlg.ShowDialog(this) != DialogResult.OK) { Reply(id, false, null, null); return; }
                try
                {
                    File.WriteAllText(dlg.FileName, text, new UTF8Encoding(false));
                    Reply(id, true, dlg.FileName, null);
                }
                catch (Exception ex) { Reply(id, false, null, "Could not save: " + ex.Message); }
            }
        }

        private void Reply(object id, bool ok, string path, string error)
        {
            try { web.CoreWebView2.PostWebMessageAsJson(json.Serialize(new Dictionary<string, object> { { "id", id }, { "ok", ok }, { "path", path }, { "error", error } })); }
            catch { }
        }

        private static void OpenLink(string uri)
        {
            if (string.IsNullOrEmpty(uri) || !(uri.StartsWith("https://") || uri.StartsWith("http://"))) return;
            try { Process.Start(new ProcessStartInfo(uri) { UseShellExecute = true }); } catch { }
        }
    }
}
