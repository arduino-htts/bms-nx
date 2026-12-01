// AudioOptimizer - shrinks the keysounds of a BMS library.
//
// Converts WAV (and re-encodes OGG) to Ogg Vorbis at the bitrate and channel count
// you pick, which is the format bms-nx loads first: smaller files mean faster
// loading and less card space.
//
// Build (no SDK needed, csc ships with the .NET Framework):
//   csc /target:winexe /out:AudioOptimizer.exe /r:System.Windows.Forms.dll ^
//       /r:System.Drawing.dll AudioOptimizer.cs

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Windows.Forms;

namespace AudioOptimizer
{
    static class Program
    {
        [STAThread]
        static void Main(string[] args)
        {
            if (args.Length > 0 && args[0] == "--selftest")
            {
                Console.WriteLine("ffmpeg: " + Ffmpeg.Locate());
                return;
            }
            if (args.Length > 1 && args[0] == "--run")
            {
                Headless.Execute(args);
                return;
            }
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new MainForm());
        }
    }

    static class Ffmpeg
    {
        public static string Locate()
        {
            string beside = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "ffmpeg.exe");
            if (File.Exists(beside)) return beside;

            string path = Environment.GetEnvironmentVariable("PATH");
            if (path != null)
            {
                foreach (string dir in path.Split(';'))
                {
                    if (dir.Trim().Length == 0) continue;
                    try
                    {
                        string candidate = Path.Combine(dir.Trim(), "ffmpeg.exe");
                        if (File.Exists(candidate)) return candidate;
                    }
                    catch (Exception) { }
                }
            }
            return "";
        }

        public static int Run(string exe, string arguments)
        {
            ProcessStartInfo info = new ProcessStartInfo(exe, arguments);
            info.CreateNoWindow = true;
            info.UseShellExecute = false;
            info.RedirectStandardError = true;
            info.RedirectStandardOutput = true;
            using (Process process = new Process())
            {
                process.StartInfo = info;
                process.Start();
                process.StandardError.ReadToEnd();
                process.WaitForExit();
                return process.ExitCode;
            }
        }
    }

    static class Headless
    {
        // --run <folder> [--quality 3] [--rate 44100] [--mono] [--delete] [--min-kb 4]
        public static void Execute(string[] args)
        {
            MainForm form = new MainForm();
            form.SetRoot(args[1]);
            for (int i = 2; i < args.Length; i++)
            {
                string a = args[i];
                if (a == "--mono") form.SetMono(true);
                else if (a == "--delete") form.SetDeleteOriginals(true);
                else if (a == "--quality" && i + 1 < args.Length) form.SetQuality(args[++i]);
                else if (a == "--rate" && i + 1 < args.Length) form.SetRate(args[++i]);
                else if (a == "--min-kb" && i + 1 < args.Length) form.SetMinKb(args[++i]);
            }
            form.RunSynchronously();
            Console.WriteLine(form.TakeLog());
            Console.WriteLine(form.TakeSummary());
        }
    }

    public class MainForm : Form
    {
        private TextBox _root = new TextBox();
        private TextBox _ffmpeg = new TextBox();
        private ComboBox _rate = new ComboBox();
        private NumericUpDown _quality = new NumericUpDown();
        private NumericUpDown _minKb = new NumericUpDown();
        private CheckBox _mono = new CheckBox();
        private CheckBox _deleteOriginals = new CheckBox();
        private CheckBox _skipOgg = new CheckBox();
        private Button _start = new Button();
        private Button _stop = new Button();
        private ProgressBar _progress = new ProgressBar();
        private TextBox _log = new TextBox();
        private Label _status = new Label();

        private System.Threading.Thread _worker;
        private volatile bool _cancel;
        private int _done;
        private int _total;
        private long _savedBytes;

        public MainForm()
        {
            Text = "bms-nx keysound optimizer";
            Width = 900;
            Height = 620;
            MinimumSize = new Size(780, 560);
            StartPosition = FormStartPosition.CenterScreen;

            Label lblRoot = new Label();
            lblRoot.Text = "Song folder";
            lblRoot.SetBounds(12, 14, 84, 20);
            Controls.Add(lblRoot);

            _root.SetBounds(100, 11, 660, 23);
            Controls.Add(_root);

            Button browse = new Button();
            browse.Text = "...";
            browse.SetBounds(766, 10, 34, 24);
            browse.Click += delegate
            {
                FolderBrowserDialog dialog = new FolderBrowserDialog();
                dialog.Description = "Pick the folder that holds your songs, or a single song folder";
                if (dialog.ShowDialog() == DialogResult.OK) _root.Text = dialog.SelectedPath;
            };
            Controls.Add(browse);

            GroupBox encode = new GroupBox();
            encode.Text = "Encode to Ogg Vorbis";
            encode.SetBounds(12, 44, 852, 96);
            Controls.Add(encode);

            Label lblQuality = new Label();
            lblQuality.Text = "quality 0-10";
            lblQuality.SetBounds(14, 26, 80, 20);
            encode.Controls.Add(lblQuality);

            _quality.SetBounds(100, 24, 60, 22);
            _quality.Minimum = 0;
            _quality.Maximum = 10;
            _quality.Value = 3;
            encode.Controls.Add(_quality);

            Label lblRate = new Label();
            lblRate.Text = "sample rate";
            lblRate.SetBounds(184, 26, 80, 20);
            encode.Controls.Add(lblRate);

            _rate.SetBounds(268, 24, 110, 22);
            _rate.DropDownStyle = ComboBoxStyle.DropDownList;
            _rate.Items.AddRange(new object[] { "keep", "48000", "44100", "32000", "22050" });
            _rate.SelectedIndex = 2;
            encode.Controls.Add(_rate);

            Label lblMin = new Label();
            lblMin.Text = "skip under (KB)";
            lblMin.SetBounds(400, 26, 96, 20);
            encode.Controls.Add(lblMin);

            _minKb.SetBounds(500, 24, 60, 22);
            _minKb.Minimum = 0;
            _minKb.Maximum = 4096;
            _minKb.Value = 4;
            encode.Controls.Add(_minKb);

            _mono.Text = "downmix to mono (half the size)";
            _mono.SetBounds(14, 56, 240, 22);
            encode.Controls.Add(_mono);

            _skipOgg.Text = "leave existing .ogg alone";
            _skipOgg.SetBounds(270, 56, 200, 22);
            encode.Controls.Add(_skipOgg);

            Label hint = new Label();
            hint.Text = "Keysounds are short; quality 3 and mono is usually inaudible and much smaller. "
                      + "The player prefers .ogg over .wav, so charts keep working.";
            hint.SetBounds(480, 52, 366, 36);
            hint.ForeColor = Color.DimGray;
            encode.Controls.Add(hint);

            Label lblFfmpeg = new Label();
            lblFfmpeg.Text = "ffmpeg";
            lblFfmpeg.SetBounds(12, 150, 50, 20);
            Controls.Add(lblFfmpeg);

            _ffmpeg.SetBounds(64, 147, 700, 23);
            Controls.Add(_ffmpeg);

            Button browseFfmpeg = new Button();
            browseFfmpeg.Text = "...";
            browseFfmpeg.SetBounds(770, 146, 34, 24);
            browseFfmpeg.Click += delegate
            {
                OpenFileDialog dialog = new OpenFileDialog();
                dialog.Filter = "ffmpeg.exe|ffmpeg.exe";
                if (dialog.ShowDialog() == DialogResult.OK) _ffmpeg.Text = dialog.FileName;
            };
            Controls.Add(browseFfmpeg);

            _deleteOriginals.Text = "delete the original .wav after a successful conversion";
            _deleteOriginals.SetBounds(12, 182, 420, 22);
            Controls.Add(_deleteOriginals);

            _start.Text = "Start";
            _start.SetBounds(12, 212, 96, 30);
            _start.Click += delegate { StartWork(); };
            Controls.Add(_start);

            _stop.Text = "Stop";
            _stop.SetBounds(116, 212, 96, 30);
            _stop.Enabled = false;
            _stop.Click += delegate { _cancel = true; };
            Controls.Add(_stop);

            _progress.SetBounds(224, 216, 640, 22);
            Controls.Add(_progress);

            _status.Text = "Pick a folder, then Start.";
            _status.SetBounds(12, 250, 840, 20);
            Controls.Add(_status);

            _log.Multiline = true;
            _log.ScrollBars = ScrollBars.Vertical;
            _log.ReadOnly = true;
            _log.SetBounds(12, 276, 852, 296);
            _log.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right | AnchorStyles.Bottom;
            _log.BackColor = Color.FromArgb(16, 18, 24);
            _log.ForeColor = Color.Gainsboro;
            _log.Font = new Font(FontFamily.GenericMonospace, 8.5f);
            Controls.Add(_log);

            _ffmpeg.Text = Ffmpeg.Locate();
        }

        public void SetRoot(string path) { _root.Text = path; }
        public void SetMono(bool on) { _mono.Checked = on; }
        public void SetDeleteOriginals(bool on) { _deleteOriginals.Checked = on; }
        public void SetQuality(string value) { _quality.Value = decimal.Parse(value); }
        public void SetMinKb(string value) { _minKb.Value = decimal.Parse(value); }
        public void SetRate(string value)
        {
            if (value == "keep") { _rate.SelectedIndex = 0; return; }
            int index = _rate.Items.IndexOf(value);
            if (index >= 0) _rate.SelectedIndex = index;
        }

        public string TakeLog() { return _log.Text; }

        public string TakeSummary()
        {
            return "processed " + _done + " / " + _total + ", saved " +
                   (_savedBytes / (1024.0 * 1024.0)).ToString("0.0", CultureInfo.InvariantCulture) + " MB";
        }

        public void RunSynchronously()
        {
            if (!File.Exists(_ffmpeg.Text.Trim())) _ffmpeg.Text = Ffmpeg.Locate();
            Work();
        }

        private void Log(string message)
        {
            if (InvokeRequired)
            {
                BeginInvoke(new Action<string>(Log), new object[] { message });
                return;
            }
            _log.AppendText(message + Environment.NewLine);
        }

        private void Status(string message)
        {
            if (InvokeRequired)
            {
                BeginInvoke(new Action<string>(Status), new object[] { message });
                return;
            }
            _status.Text = message;
        }

        private void Progress(int done)
        {
            if (InvokeRequired)
            {
                BeginInvoke(new Action<int>(Progress), new object[] { done });
                return;
            }
            if (_total > 0)
            {
                _progress.Maximum = _total;
                _progress.Value = Math.Min(done, _total);
            }
            _status.Text = done + " / " + _total + " files";
        }

        private void Finish()
        {
            if (InvokeRequired)
            {
                BeginInvoke(new Action(Finish));
                return;
            }
            _start.Enabled = true;
            _stop.Enabled = false;
        }

        private void StartWork()
        {
            if (_worker != null && _worker.IsAlive) return;
            string root = _root.Text.Trim();
            if (root.Length == 0 || !Directory.Exists(root))
            {
                MessageBox.Show("Pick an existing folder first.", "audio optimizer");
                return;
            }
            if (!File.Exists(_ffmpeg.Text.Trim()))
            {
                MessageBox.Show("ffmpeg.exe was not found.", "audio optimizer");
                return;
            }
            _cancel = false;
            _done = 0;
            _total = 0;
            _savedBytes = 0;
            _log.Clear();
            _start.Enabled = false;
            _stop.Enabled = true;
            _worker = new System.Threading.Thread(Work);
            _worker.IsBackground = true;
            _worker.Start();
        }

        private void Work()
        {
            string root = _root.Text.Trim();
            string ffmpeg = _ffmpeg.Text.Trim();
            try
            {
                HashSet<string> seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                List<string> files = new List<string>();
                foreach (string pattern in new string[] { "*.wav", "*.WAV", "*.ogg", "*.OGG" })
                {
                    try
                    {
                        foreach (string found in Directory.GetFiles(root, pattern, SearchOption.AllDirectories))
                            if (seen.Add(found)) files.Add(found);
                    }
                    catch (Exception) { }
                }

                List<string> work = new List<string>();
                foreach (string file in files)
                {
                    string ext = Path.GetExtension(file).ToLowerInvariant();
                    if (ext == ".ogg" && _skipOgg.Checked) continue;
                    if (new FileInfo(file).Length / 1024 < (long)_minKb.Value) continue;
                    work.Add(file);
                }

                _total = work.Count;
                Progress(0);
                if (_total == 0)
                {
                    Log("Nothing to do under " + root);
                    Finish();
                    return;
                }
                Log("Found " + _total + " files.");
                if (_mono.Checked) Log("Downmixing to mono.");
                Log("");

                foreach (string file in work)
                {
                    if (_cancel) break;
                    _done++;
                    try { Convert(file, ffmpeg); }
                    catch (Exception error) { Log("  ! " + Path.GetFileName(file) + ": " + error.Message); }
                    Progress(_done);
                }

                Log("");
                Log("Done. " + _done + " of " + _total + " processed, saved " +
                    (_savedBytes / (1024.0 * 1024.0)).ToString("0.0", CultureInfo.InvariantCulture) + " MB.");
            }
            catch (Exception error)
            {
                Log("stopped: " + error.Message);
            }
            Finish();
        }

        private void Convert(string input, string ffmpeg)
        {
            string ext = Path.GetExtension(input).ToLowerInvariant();
            bool isWav = ext == ".wav";
            string target = isWav ? Path.ChangeExtension(input, ".ogg") : input;
            string temporary = target + ".tmp.ogg";

            string filters = "";
            if (_mono.Checked) filters = "-ac 1 ";
            if (_rate.SelectedIndex > 0) filters += "-ar " + (string)_rate.Items[_rate.SelectedIndex] + " ";

            string args = string.Format(CultureInfo.InvariantCulture,
                "-y -v error -i \"{0}\" -c:a libvorbis -q:a {1} {2}\"{3}\"",
                input, (int)_quality.Value, filters, temporary);

            if (Ffmpeg.Run(ffmpeg, args) != 0 || !File.Exists(temporary))
            {
                Log("  ! " + Path.GetFileName(input) + ": ffmpeg failed");
                try { File.Delete(temporary); } catch (Exception) { }
                return;
            }

            long before = new FileInfo(input).Length;
            long after = new FileInfo(temporary).Length;

            if (!isWav && after >= before)
            {
                // Re-encoding already compressed audio made it bigger; keep the original.
                File.Delete(temporary);
                return;
            }

            if (File.Exists(target)) File.Delete(target);
            File.Move(temporary, target);
            if (isWav && _deleteOriginals.Checked) File.Delete(input);
            _savedBytes += Math.Max(0, before - after);

            Log(string.Format(CultureInfo.InvariantCulture, "{0,-28} {1,7} KB -> {2,7} KB",
                Path.GetFileName(input), before / 1024, after / 1024));
        }
    }
}
