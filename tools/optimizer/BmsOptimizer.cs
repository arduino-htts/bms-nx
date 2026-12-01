// BmsOptimizer - prepares a BMS library for bms-nx.
//
// Converts BGA video to MPEG-1, re-encodes heavy artwork, and turns WAV keysounds
// into OGG. Everything is written next to the original file with the extension the
// player looks for first, so no chart file has to be edited.
//
// Build (no SDK needed, csc ships with the .NET Framework):
//   csc /target:winexe /out:BmsOptimizer.exe /r:System.Windows.Forms.dll ^
//       /r:System.Drawing.dll BmsOptimizer.cs

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Text;
using System.Threading;
using System.Windows.Forms;

namespace BmsOptimizer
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

    static class Headless
    {
        // --run <folder> [--bga] [--images] [--audio] [--delete] [--bitrate N] [--width N] [--ogg Q]
        public static void Execute(string[] args)
        {
            MainForm form = new MainForm();
            form.SetRoot(args[1]);
            form.SetConvertBga(false);
            form.SetConvertImages(false);
            form.SetConvertAudio(false);
            for (int i = 2; i < args.Length; i++)
            {
                string a = args[i];
                if (a == "--bga") form.SetConvertBga(true);
                else if (a == "--images") form.SetConvertImages(true);
                else if (a == "--audio") form.SetConvertAudio(true);
                else if (a == "--delete") form.SetDeleteOriginals(true);
                else if (a == "--fixmpg") form.SetFixMpg(true);
                else if (a == "--bitrate" && i + 1 < args.Length) form.SetBitrate(args[++i]);
                else if (a == "--width" && i + 1 < args.Length) form.SetWidth(args[++i]);
                else if (a == "--ogg" && i + 1 < args.Length) form.SetOggQuality(args[++i]);
            }
            form.RunSynchronously();
            Console.WriteLine(form.TakeLog());
            Console.WriteLine(form.TakeSummary());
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

        // Runs ffmpeg and returns its exit code; the log receives stderr.
        public static int Run2(string exe, string arguments, out string output)
        {
            return Run(exe, arguments, out output);
        }

        public static int Run(string exe, string arguments, out string output)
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
                string err = process.StandardError.ReadToEnd();
                process.WaitForExit();
                output = err;
                return process.ExitCode;
            }
        }
    }

    public class MainForm : Form
    {
        private TextBox _root = new TextBox();
        private TextBox _ffmpeg = new TextBox();
        private CheckBox _bga = new CheckBox();
        private CheckBox _images = new CheckBox();
        private CheckBox _audio = new CheckBox();
        private CheckBox _deleteOriginals = new CheckBox();
        private CheckBox _fixMpg = new CheckBox();
        private NumericUpDown _bitrate = new NumericUpDown();
        private NumericUpDown _width = new NumericUpDown();
        private NumericUpDown _maxImage = new NumericUpDown();
        private NumericUpDown _jpegQuality = new NumericUpDown();
        private NumericUpDown _oggQuality = new NumericUpDown();
        private Button _start = new Button();
        private Button _stop = new Button();
        private ProgressBar _progress = new ProgressBar();
        private TextBox _log = new TextBox();
        private Label _status = new Label();

        private Thread _worker;
        private volatile bool _cancel;
        private int _done;
        private int _total;
        private long _savedBytes;

        public MainForm()
        {
            Text = "bms-nx library optimizer";
            Width = 960;
            Height = 740;
            MinimumSize = new Size(860, 700);
            StartPosition = FormStartPosition.CenterScreen;

            // ---- folder ----------------------------------------------------
            Label lblRoot = new Label();
            lblRoot.Text = "BMS folder";
            lblRoot.SetBounds(12, 15, 80, 20);
            Controls.Add(lblRoot);

            _root.SetBounds(96, 12, 700, 23);
            _root.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            Controls.Add(_root);

            Button browseRoot = new Button();
            browseRoot.Text = "...";
            browseRoot.SetBounds(804, 11, 34, 24);
            browseRoot.Anchor = AnchorStyles.Top | AnchorStyles.Right;
            browseRoot.Click += delegate
            {
                FolderBrowserDialog dialog = new FolderBrowserDialog();
                dialog.Description = "Pick the folder that holds your songs (the one with the song folders inside)";
                if (dialog.ShowDialog() == DialogResult.OK) _root.Text = dialog.SelectedPath;
            };
            Controls.Add(browseRoot);

            // ---- video -----------------------------------------------------
            GroupBox videoGroup = new GroupBox();
            videoGroup.Text = "BGA video -> MPEG-1";
            videoGroup.SetBounds(12, 46, 452, 106);
            Controls.Add(videoGroup);

            _bga.Text = "convert";
            _bga.SetBounds(14, 24, 80, 22);
            _bga.Checked = true;
            videoGroup.Controls.Add(_bga);

            Label lblBitrate = new Label();
            lblBitrate.Text = "bitrate (kbps)";
            lblBitrate.SetBounds(104, 26, 88, 20);
            videoGroup.Controls.Add(lblBitrate);

            _bitrate.SetBounds(196, 24, 64, 22);
            _bitrate.Minimum = 200;
            _bitrate.Maximum = 5000;
            _bitrate.Increment = 100;
            _bitrate.Value = 1200;
            videoGroup.Controls.Add(_bitrate);

            Label lblWidth = new Label();
            lblWidth.Text = "max width";
            lblWidth.SetBounds(276, 26, 70, 20);
            videoGroup.Controls.Add(lblWidth);

            _width.SetBounds(350, 24, 64, 22);
            _width.Minimum = 256;
            _width.Maximum = 1920;
            _width.Increment = 32;
            _width.Value = 640;
            videoGroup.Controls.Add(_width);

            Label videoHint = new Label();
            videoHint.Text = "Only MPEG-1 is decoded on the console.\n640 x 480 at 1200 kbps is a good default.";
            videoHint.SetBounds(14, 56, 424, 40);
            videoHint.ForeColor = Color.DimGray;
            videoGroup.Controls.Add(videoHint);

            // ---- images ----------------------------------------------------
            GroupBox imageGroup = new GroupBox();
            imageGroup.Text = "Images";
            imageGroup.SetBounds(474, 46, 470, 106);
            imageGroup.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            Controls.Add(imageGroup);

            _images.Text = "optimise";
            _images.SetBounds(14, 24, 80, 22);
            _images.Checked = true;
            imageGroup.Controls.Add(_images);

            Label lblMaxImage = new Label();
            lblMaxImage.Text = "max width";
            lblMaxImage.SetBounds(104, 26, 70, 20);
            imageGroup.Controls.Add(lblMaxImage);

            _maxImage.SetBounds(178, 24, 64, 22);
            _maxImage.Minimum = 320;
            _maxImage.Maximum = 4096;
            _maxImage.Increment = 64;
            _maxImage.Value = 1280;
            imageGroup.Controls.Add(_maxImage);

            Label lblJpeg = new Label();
            lblJpeg.Text = "JPEG q";
            lblJpeg.SetBounds(258, 26, 54, 20);
            imageGroup.Controls.Add(lblJpeg);

            _jpegQuality.SetBounds(316, 24, 54, 22);
            _jpegQuality.Minimum = 40;
            _jpegQuality.Maximum = 100;
            _jpegQuality.Value = 85;
            imageGroup.Controls.Add(_jpegQuality);

            Label imageHint = new Label();
            imageHint.Text = "BMP and TGA become PNG; oversized PNG and JPEG are shrunk.";
            imageHint.SetBounds(14, 56, 440, 40);
            imageHint.ForeColor = Color.DimGray;
            imageGroup.Controls.Add(imageHint);

            // ---- keysounds -------------------------------------------------
            GroupBox audioGroup = new GroupBox();
            audioGroup.Text = "Keysounds";
            audioGroup.SetBounds(12, 160, 452, 74);
            Controls.Add(audioGroup);

            _audio.Text = "WAV -> OGG";
            _audio.SetBounds(14, 26, 120, 22);
            _audio.Checked = true;
            audioGroup.Controls.Add(_audio);

            Label lblOgg = new Label();
            lblOgg.Text = "quality (0-10)";
            lblOgg.SetBounds(150, 28, 96, 20);
            audioGroup.Controls.Add(lblOgg);

            _oggQuality.SetBounds(250, 26, 54, 22);
            _oggQuality.Minimum = 0;
            _oggQuality.Maximum = 10;
            _oggQuality.Value = 3;
            audioGroup.Controls.Add(_oggQuality);

            // ---- ffmpeg ----------------------------------------------------
            Label lblFfmpeg = new Label();
            lblFfmpeg.Text = "ffmpeg";
            lblFfmpeg.SetBounds(474, 168, 50, 20);
            Controls.Add(lblFfmpeg);

            _ffmpeg.SetBounds(528, 165, 382, 23);
            _ffmpeg.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            Controls.Add(_ffmpeg);

            Button browseFfmpeg = new Button();
            browseFfmpeg.Text = "...";
            browseFfmpeg.SetBounds(910, 164, 34, 24);
            browseFfmpeg.Anchor = AnchorStyles.Top | AnchorStyles.Right;
            browseFfmpeg.Click += delegate
            {
                OpenFileDialog dialog = new OpenFileDialog();
                dialog.Filter = "ffmpeg.exe|ffmpeg.exe";
                if (dialog.ShowDialog() == DialogResult.OK) _ffmpeg.Text = dialog.FileName;
            };
            Controls.Add(browseFfmpeg);

            // ---- options ---------------------------------------------------
            _fixMpg.Text = "repair existing .mpg files (MPEG-2 or program stream)";
            _fixMpg.SetBounds(12, 246, 430, 22);
            _fixMpg.Checked = true;
            Controls.Add(_fixMpg);

            _deleteOriginals.Text = "delete originals after a successful conversion";
            _deleteOriginals.SetBounds(474, 246, 430, 22);
            Controls.Add(_deleteOriginals);

            // ---- actions ---------------------------------------------------
            _start.Text = "Start";
            _start.SetBounds(12, 278, 96, 30);
            _start.Click += delegate { StartWork(); };
            Controls.Add(_start);

            _stop.Text = "Stop";
            _stop.SetBounds(116, 278, 96, 30);
            _stop.Enabled = false;
            _stop.Click += delegate { _cancel = true; };
            Controls.Add(_stop);

            _progress.SetBounds(224, 282, 720, 22);
            _progress.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            Controls.Add(_progress);

            _status.Text = "Pick a folder, then Start.";
            _status.SetBounds(12, 318, 932, 20);
            _status.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            Controls.Add(_status);

            // ---- log -------------------------------------------------------
            _log.Multiline = true;
            _log.ScrollBars = ScrollBars.Vertical;
            _log.ReadOnly = true;
            _log.SetBounds(12, 346, 932, 268);
            _log.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right | AnchorStyles.Bottom;
            _log.BackColor = Color.FromArgb(16, 18, 24);
            _log.ForeColor = Color.Gainsboro;
            _log.Font = new Font(FontFamily.GenericMonospace, 8.5f);
            Controls.Add(_log);

            // ---- one-click, tucked under the log ---------------------------
            Button oneClick = new Button();
            oneClick.Text = "One-click BGA: 25 fps, 480p, MPEG-1, no audio, delete sources";
            oneClick.SetBounds(12, 626, 932, 36);
            oneClick.Anchor = AnchorStyles.Left | AnchorStyles.Right | AnchorStyles.Bottom;
            oneClick.Click += delegate { OneClickBga(); };
            Controls.Add(oneClick);

            _ffmpeg.Text = Ffmpeg.Locate();
        }

        public void SetRoot(string path) { _root.Text = path; }
        public void SetConvertBga(bool on) { _bga.Checked = on; }
        public void SetConvertImages(bool on) { _images.Checked = on; }
        public void SetConvertAudio(bool on) { _audio.Checked = on; }
        public void SetDeleteOriginals(bool on) { _deleteOriginals.Checked = on; }
        public void SetFixMpg(bool on) { _fixMpg.Checked = on; }
        public void SetBitrate(string value) { _bitrate.Value = decimal.Parse(value); }
        public void SetWidth(string value) { _width.Value = decimal.Parse(value); }
        public void SetOggQuality(string value) { _oggQuality.Value = decimal.Parse(value); }

        public string TakeLog() { return _log.Text; }

        public string TakeSummary()
        {
            return "processed " + _done + " / " + _total + ", saved " +
                   (_savedBytes / (1024.0 * 1024.0)).ToString("0.0", CultureInfo.InvariantCulture) + " MB";
        }

        // Runs the same work the buttons start, but on this thread.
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

        private void SetStatus(string message)
        {
            if (InvokeRequired)
            {
                BeginInvoke(new Action<string>(SetStatus), new object[] { message });
                return;
            }
            _status.Text = message;
        }

        private void StartWork()
        {
            if (_worker != null && _worker.IsAlive) return;
            string root = _root.Text.Trim();
            if (root.Length == 0 || !Directory.Exists(root))
            {
                MessageBox.Show("Pick an existing folder first.", "bms-nx optimizer");
                return;
            }
            bool needsFfmpeg = _bga.Checked || _audio.Checked;
            if (needsFfmpeg && !File.Exists(_ffmpeg.Text.Trim()))
            {
                MessageBox.Show("ffmpeg.exe was not found. Point the ffmpeg box at it, or untick the options that need it.",
                    "bms-nx optimizer");
                return;
            }

            _cancel = false;
            _done = 0;
            _total = 0;
            _savedBytes = 0;
            _log.Clear();
            _start.Enabled = false;
            _stop.Enabled = true;
            _worker = new Thread(Work);
            _worker.IsBackground = true;
            _worker.Start();
        }

        private void Work()
        {
            string root = _root.Text.Trim();
            string ffmpeg = _ffmpeg.Text.Trim();
            try
            {
                HashSet<string> seenPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                List<string> files = new List<string>();
                foreach (string pattern in new string[] { "*.avi", "*.wmv", "*.mp4", "*.mov", "*.mkv", "*.webm",
                                                          "*.bmp", "*.tga", "*.png", "*.jpg", "*.jpeg", "*.wav",
                                                          "*.mpg", "*.MPG", "*.mpeg", "*.MPEG" })
                {
                    try
                    {
                        foreach (string found in Directory.GetFiles(root, pattern, SearchOption.AllDirectories))
                            if (seenPaths.Add(found)) files.Add(found);
                    }
                    catch (Exception) { }
                }

                List<string> work = new List<string>();
                foreach (string file in files)
                {
                    string ext = Path.GetExtension(file).ToLowerInvariant();
                    if (_bga.Checked && (ext == ".avi" || ext == ".wmv" || ext == ".mp4" || ext == ".mov" ||
                                          ext == ".mkv" || ext == ".webm")) work.Add(file);
                    else if (_images.Checked && (ext == ".bmp" || ext == ".tga" || ext == ".png" ||
                                                  ext == ".jpg" || ext == ".jpeg")) work.Add(file);
                    else if (_audio.Checked && ext == ".wav") work.Add(file);
                    else if (_fixMpg.Checked && (ext == ".mpg" || ext == ".mpeg") && NeedsRepair(file))
                        work.Add(file);
                }

                _total = work.Count;
                Report(0);
                if (_total == 0)
                {
                    Log("Nothing to do: no matching files under " + root);
                    Finish();
                    return;
                }
                Log("Found " + _total + " files to look at.");

                foreach (string file in work)
                {
                    if (_cancel) break;
                    _done++;
                    string ext = Path.GetExtension(file).ToLowerInvariant();
                    try
                    {
                        if (ext == ".avi" || ext == ".wmv" || ext == ".mp4" || ext == ".mov" ||
                            ext == ".mkv" || ext == ".webm")
                        {
                            ConvertVideo(file, ffmpeg);
                        }
                        else if (ext == ".wav")
                        {
                            ConvertAudio(file, ffmpeg);
                        }
                        else if (ext == ".mpg" || ext == ".mpeg")
                        {
                            RepairVideo(file, ffmpeg);
                        }
                        else
                        {
                            ConvertImage(file);
                        }
                    }
                    catch (Exception error)
                    {
                        Log("  ! " + Path.GetFileName(file) + ": " + error.Message);
                    }
                    Report(_done);
                }

                Log("");
                Log("Done. " + _done + " of " + _total + " processed, " +
                    (_savedBytes / (1024.0 * 1024.0)).ToString("0.0", CultureInfo.InvariantCulture) +
                    " MB of originals replaced.");
            }
            catch (Exception error)
            {
                Log("stopped: " + error.Message);
            }
            Finish();
        }

        private void Report(int done)
        {
            if (InvokeRequired)
            {
                BeginInvoke(new Action<int>(Report), new object[] { done });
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

        // Everything the console needs and nothing it does not: 25 fps, 480p with
        // the 4:3 frame preserved, MPEG-1 elementary stream, no audio track. The
        // source is removed once the new file decodes.
        private void OneClickBga()
        {
            string root = _root.Text.Trim();
            if (root.Length == 0 || !Directory.Exists(root))
            {
                MessageBox.Show("Pick an existing folder first.", "bms-nx optimizer");
                return;
            }
            string ffmpeg = _ffmpeg.Text.Trim();
            if (!File.Exists(ffmpeg)) ffmpeg = Ffmpeg.Locate();
            if (!File.Exists(ffmpeg))
            {
                MessageBox.Show("ffmpeg.exe was not found.", "bms-nx optimizer");
                return;
            }

            if (MessageBox.Show("Convert every video under\n" + root +
                                "\nto 25 fps 480p MPEG-1 and delete the sources?",
                                "bms-nx optimizer", MessageBoxButtons.OKCancel) != DialogResult.OK)
                return;

            HashSet<string> seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            List<string> videos = new List<string>();
            foreach (string pattern in new string[] { "*.avi", "*.wmv", "*.mp4", "*.mov", "*.mkv",
                                                      "*.webm", "*.mpg", "*.mpeg", "*.MPG", "*.MPEG" })
            {
                try
                {
                    foreach (string found in Directory.GetFiles(root, pattern, SearchOption.AllDirectories))
                        if (seen.Add(found)) videos.Add(found);
                }
                catch (Exception) { }
            }

            if (videos.Count == 0)
            {
                MessageBox.Show("No video files found.", "bms-nx optimizer");
                return;
            }

            _log.Clear();
            Log("One-click BGA: " + videos.Count + " files, 25 fps, 480p 4:3, MPEG-1, no audio.");
            Log("");
            int done = 0;
            long before = 0;
            long after = 0;
            foreach (string input in videos)
            {
                done++;
                string temporary = input + ".tmp.mpg";
                string args = string.Format(CultureInfo.InvariantCulture,
                    "-y -v error -i \"{0}\" -c:v mpeg1video -b:v {1}k -maxrate {1}k " +
                    "-bufsize {2}k -vf \"fps=25,scale=640:480:force_original_aspect_ratio=decrease," +
                    "pad=640:480:(ow-iw)/2:(oh-ih)/2,setsar=1\" -pix_fmt yuv420p -an -r 25 " +
                    "-f mpeg1video \"{3}\"",
                    input, (int)_bitrate.Value, (int)_bitrate.Value * 2, temporary);

                string ignored;
                if (Ffmpeg.Run2(ffmpeg, args, out ignored) != 0 || !File.Exists(temporary))
                {
                    Log("  ! " + Path.GetFileName(input) + ": failed");
                    try { File.Delete(temporary); } catch (Exception) { }
                    continue;
                }

                long sizeBefore = new FileInfo(input).Length;
                long sizeAfter = new FileInfo(temporary).Length;
                string target = Path.ChangeExtension(input, ".mpg");
                if (File.Exists(target)) File.Delete(target);
                File.Move(temporary, target);
                if (!string.Equals(input, target, StringComparison.OrdinalIgnoreCase) && File.Exists(input))
                    File.Delete(input);

                before += sizeBefore;
                after += sizeAfter;
                Log(string.Format(CultureInfo.InvariantCulture, "{0,-34} {1,7} KB -> {2,7} KB",
                    Path.GetFileName(input), sizeBefore / 1024, sizeAfter / 1024));
            }

            Log("");
            Log("Done. " + done + " files, " + (before / 1048576) + " MB -> " + (after / 1048576) + " MB.");
            MessageBox.Show("Converted " + done + " files.\n" + (before / 1048576) + " MB -> " +
                            (after / 1048576) + " MB", "bms-nx optimizer");
        }

        private void ConvertVideo(string input, string ffmpeg)
        {
            string output = Path.ChangeExtension(input, ".mpg");
            if (File.Exists(output))
            {
                Log("skip (already converted) " + Path.GetFileName(input));
                return;
            }

            long before = new FileInfo(input).Length;
            string args = string.Format(CultureInfo.InvariantCulture,
                "-y -i \"{0}\" -c:v mpeg1video -b:v {1}k -maxrate {1}k -bufsize {2}k " +
                "-vf scale={3}:-2 -an -f mpeg1video \"{4}\"",
                input, (int)_bitrate.Value, (int)_bitrate.Value * 2, (int)_width.Value, output);

            string outputText;
            int code = Ffmpeg.Run(ffmpeg, args, out outputText);
            if (code != 0 || !File.Exists(output))
            {
                Log("  ! " + Path.GetFileName(input) + ": ffmpeg failed");
                return;
            }

            long after = new FileInfo(output).Length;
            Log("video " + Path.GetFileName(input) + " -> " + Path.GetFileName(output) + "  " +
                (before / 1024) + " KB -> " + (after / 1024) + " KB");
            if (_deleteOriginals.Checked && after > 0 && after < before)
            {
                File.Delete(input);
                _savedBytes += before - after;
            }
        }

        // True when the file is not a raw MPEG-1 elementary stream, which is the
        // only thing the console can decode: an MPEG-2 stream, or a program
        // stream where pack headers sit in front of the video.
        private static bool NeedsRepair(string path)
        {
            byte[] head;
            try
            {
                using (FileStream stream = new FileStream(path, FileMode.Open, FileAccess.Read))
                {
                    head = new byte[65536];
                    int got = stream.Read(head, 0, head.Length);
                    Array.Resize(ref head, got);
                }
            }
            catch (Exception)
            {
                return false;
            }

            for (int i = 0; i + 3 < head.Length; i++)
            {
                if (head[i] != 0 || head[i + 1] != 0 || head[i + 2] != 1) continue;
                if (head[i + 3] == 0xBA) return true;       // pack header: program stream
                if (head[i + 3] == 0xB3)                    // sequence header: is it MPEG-2?
                {
                    int limit = Math.Min(head.Length, i + 64);
                    for (int j = i + 4; j + 3 < limit; j++)
                    {
                        if (head[j] == 0 && head[j + 1] == 0 && head[j + 2] == 1 && head[j + 3] == 0xB5)
                            return true;                    // sequence extension
                    }
                    return false;
                }
            }
            return true;  // no sequence header at all: rebuild it
        }

        private void RepairVideo(string input, string ffmpeg)
        {
            string temporary = input + ".repair.mpg";
            string args = string.Format(CultureInfo.InvariantCulture,
                "-y -i \"{0}\" -c:v mpeg1video -b:v {1}k -maxrate {1}k -bufsize {2}k " +
                "-vf scale={3}:-2 -pix_fmt yuv420p -an -f mpeg1video \"{4}\"",
                input, (int)_bitrate.Value, (int)_bitrate.Value * 2, (int)_width.Value, temporary);

            string outputText;
            int code = Ffmpeg.Run(ffmpeg, args, out outputText);
            if (code != 0 || !File.Exists(temporary))
            {
                Log("  ! " + Path.GetFileName(input) + ": could not be repaired");
                try { File.Delete(temporary); } catch (Exception) { }
                return;
            }

            long before = new FileInfo(input).Length;
            long after = new FileInfo(temporary).Length;
            File.Delete(input);
            File.Move(temporary, input);
            Log("repair " + Path.GetFileName(input) + "  " + (before / 1024) + " KB -> " +
                (after / 1024) + " KB (now MPEG-1 elementary)");
        }

        private void ConvertAudio(string input, string ffmpeg)
        {
            string output = Path.ChangeExtension(input, ".ogg");
            if (File.Exists(output))
            {
                Log("skip (already converted) " + Path.GetFileName(input));
                return;
            }

            long before = new FileInfo(input).Length;
            string args = string.Format(CultureInfo.InvariantCulture,
                "-y -i \"{0}\" -c:a libvorbis -q:a {1} \"{2}\"", input, (int)_oggQuality.Value, output);

            string outputText;
            int code = Ffmpeg.Run(ffmpeg, args, out outputText);
            if (code != 0 || !File.Exists(output))
            {
                Log("  ! " + Path.GetFileName(input) + ": ffmpeg failed");
                return;
            }

            long after = new FileInfo(output).Length;
            Log("audio " + Path.GetFileName(input) + " -> " + Path.GetFileName(output) + "  " +
                (before / 1024) + " KB -> " + (after / 1024) + " KB");
            if (_deleteOriginals.Checked && after > 0)
            {
                File.Delete(input);
                _savedBytes += before - after;
            }
        }

        private void ConvertImage(string input)
        {
            string ext = Path.GetExtension(input).ToLowerInvariant();
            int maxWidth = (int)_maxImage.Value;

            Image image;
            using (FileStream source = new FileStream(input, FileMode.Open, FileAccess.Read))
            using (MemoryStream buffer = new MemoryStream())
            {
                source.CopyTo(buffer);
                buffer.Position = 0;
                image = Image.FromStream(buffer);
            }

            using (image)
            {
                bool oversized = image.Width > maxWidth;
                bool heavy = ext == ".bmp" || ext == ".tga";

                if (!oversized && !heavy)
                {
                    return;
                }

                int width = oversized ? maxWidth : image.Width;
                int height = oversized ? (int)Math.Round(image.Height * (double)maxWidth / image.Width)
                                       : image.Height;

                bool keepAlpha = Image.IsAlphaPixelFormat(image.PixelFormat);
                string target = heavy ? Path.ChangeExtension(input, ".png") : input;
                if (File.Exists(target) && target != input)
                {
                    Log("skip (already converted) " + Path.GetFileName(input));
                    return;
                }

                long before = new FileInfo(input).Length;
                string temporary = target + ".tmp";

                using (Bitmap scaled = new Bitmap(width, height, PixelFormat.Format32bppArgb))
                {
                    using (Graphics graphics = Graphics.FromImage(scaled))
                    {
                        graphics.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic;
                        graphics.DrawImage(image, 0, 0, width, height);
                    }

                    if (keepAlpha || heavy || target.EndsWith(".png", StringComparison.OrdinalIgnoreCase))
                    {
                        scaled.Save(temporary, ImageFormat.Png);
                    }
                    else
                    {
                        ImageCodecInfo codec = FindJpegCodec();
                        EncoderParameters parameters = new EncoderParameters(1);
                        parameters.Param[0] = new EncoderParameter(System.Drawing.Imaging.Encoder.Quality,
                                                                  (long)_jpegQuality.Value);
                        scaled.Save(temporary, codec, parameters);
                    }
                }

                long after = new FileInfo(temporary).Length;
                if (after >= before && target == input)
                {
                    File.Delete(temporary);
                    return;
                }
                // Replacing the file in place means the original has to go first;
                // it is already decoded in memory, so nothing is lost.
                if (File.Exists(target)) File.Delete(target);
                File.Move(temporary, target);
                if (target != input && _deleteOriginals.Checked)
                {
                    File.Delete(input);
                    _savedBytes += before - after;
                }
                Log("image " + Path.GetFileName(input) + " -> " + Path.GetFileName(target) + "  " +
                    (before / 1024) + " KB -> " + (after / 1024) + " KB  (" + width + "x" + height + ")");
            }
        }

        private static ImageCodecInfo FindJpegCodec()
        {
            foreach (ImageCodecInfo codec in ImageCodecInfo.GetImageEncoders())
            {
                if (codec.FormatID == ImageFormat.Jpeg.Guid) return codec;
            }
            return null;
        }
    }
}
