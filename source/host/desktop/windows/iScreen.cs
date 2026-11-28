using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;
using Microsoft.Win32;
using Windows.UI.Notifications;
using Windows.UI.Notifications.Management;
using Windows.UI.ViewManagement;

namespace IScreenDesktop
{
    internal static class NativeMethods
    {
        public const int WM_NCLBUTTONDOWN = 0x00A1;
        public const int HTCAPTION = 0x0002;
        public const int WM_POWERBROADCAST = 0x0218;
        public const int PBT_POWERSETTINGCHANGE = 0x8013;
        public const int DEVICE_NOTIFY_WINDOW_HANDLE = 0x00000000;

        public const int DWMWA_USE_IMMERSIVE_DARK_MODE = 20;
        public const int DWMWA_WINDOW_CORNER_PREFERENCE = 33;
        public const int DWMWCP_ROUND = 2;

        public static readonly Guid GUID_CONSOLE_DISPLAY_STATE = new Guid("6FE69556-704A-47A0-8F24-C28D936FDA47");

        [StructLayout(LayoutKind.Sequential, Pack = 4)]
        public struct POWERBROADCAST_SETTING
        {
            public Guid PowerSetting;
            public uint DataLength;
            public byte Data;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct MARGINS
        {
            public int cxLeftWidth;
            public int cxRightWidth;
            public int cyTopHeight;
            public int cyBottomHeight;
        }

        [DllImport("dwmapi.dll")]
        public static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int attrValue, int attrSize);

        [DllImport("dwmapi.dll")]
        public static extern int DwmExtendFrameIntoClientArea(IntPtr hWnd, ref MARGINS pMarInset);

        [DllImport("user32.dll", SetLastError = true)]
        public static extern IntPtr RegisterPowerSettingNotification(IntPtr hRecipient, ref Guid PowerSettingGuid, int Flags);

        [DllImport("user32.dll", SetLastError = true)]
        public static extern bool UnregisterPowerSettingNotification(IntPtr Handle);

        [DllImport("kernel32.dll")]
        public static extern IntPtr GetCurrentProcess();

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool SetProcessWorkingSetSize(IntPtr proc, IntPtr min, IntPtr max);

        [DllImport("user32.dll")]
        public static extern bool ReleaseCapture();

        [DllImport("user32.dll")]
        public static extern IntPtr SendMessage(IntPtr hWnd, int msg, int wParam, int lParam);

        [DllImport("user32.dll")]
        public static extern bool SetForegroundWindow(IntPtr hWnd);

        public static void ApplyWin11WindowChrome(IntPtr hwnd, bool dark)
        {
            if (hwnd == IntPtr.Zero) return;
            try
            {
                int darkVal = dark ? 1 : 0;
                DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, ref darkVal, sizeof(int));
                int cornerPref = DWMWCP_ROUND;
                DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, ref cornerPref, sizeof(int));
                var margins = new MARGINS { cxLeftWidth = 0, cxRightWidth = 0, cyTopHeight = 0, cyBottomHeight = 1 };
                DwmExtendFrameIntoClientArea(hwnd, ref margins);
            }
            catch { }
        }

        public static void TrimMemory()
        {
            try
            {
                GC.Collect(GC.MaxGeneration, GCCollectionMode.Optimized, false);
                SetProcessWorkingSetSize(GetCurrentProcess(), new IntPtr(-1), new IntPtr(-1));
            }
            catch { }
        }
    }

    internal sealed class RuleEntry
    {
        public string Id { get; set; } = "";
        public string Text { get; set; } = "";
        public bool Enabled { get; set; } = true;
    }

    internal sealed class AppIconProfile
    {
        public string Key { get; set; } = "";
        public string AppName { get; set; } = "";
        public string IconDataUrl { get; set; } = "";
        public string MaskB64 { get; set; } = "";
        public int AccentRgb565 { get; set; }
        public string AccentHex { get; set; } = "#7C8CF8";
        public bool SentToWorker { get; set; }
    }

    internal sealed class ActivityRecord
    {
        public string app { get; set; } = "";
        public string title { get; set; } = "";
        public bool matched { get; set; }
        public string reason { get; set; } = "";
        public string iconDataUrl { get; set; } = "";
    }

    internal static class AppIconHalftoneExtractor
    {
        private const int GridSide = 64;
        private const int SampleSide = 44;
        private const int Offset = (GridSide - SampleSide) / 2; // 10

        public static AppIconProfile BuildFromBitmap(string key, string appName, Bitmap sourceBmp)
        {
            using (Bitmap cleanBmp = sourceBmp != null ? new Bitmap(sourceBmp) : RenderFallbackMonogram(appName))
            {
                string dataUrl = EncodeThumbnailDataUrl(cleanBmp);
                Color vivid = ExtractVividColor(cleanBmp, appName, out bool isMonochrome);

                byte[,] grid = new byte[GridSide, GridSide];
                using (Bitmap scaled = new Bitmap(SampleSide, SampleSide, PixelFormat.Format32bppArgb))
                {
                    using (Graphics g = Graphics.FromImage(scaled))
                    {
                        g.Clear(Color.Transparent);
                        g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                        g.SmoothingMode = SmoothingMode.HighQuality;
                        g.DrawImage(cleanBmp, new Rectangle(0, 0, SampleSide, SampleSide));
                    }

                    Color[,] px = new Color[SampleSide, SampleSide];
                    int opaqueCount = 0;
                    int borderTotal = 0, borderOpaque = 0;
                    long bR = 0, bG = 0, bB = 0;

                    for (int y = 0; y < SampleSide; y++)
                    {
                        for (int x = 0; x < SampleSide; x++)
                        {
                            Color c = scaled.GetPixel(x, y);
                            px[y, x] = c;
                            bool op = c.A > 64;
                            if (op) opaqueCount++;
                            bool isEdge = x <= 2 || x >= SampleSide - 3 || y <= 2 || y >= SampleSide - 3;
                            if (isEdge)
                            {
                                borderTotal++;
                                if (op)
                                {
                                    borderOpaque++;
                                    bR += c.R;
                                    bG += c.G;
                                    bB += c.B;
                                }
                            }
                        }
                    }

                    double opaqueRatio = opaqueCount / (double)(SampleSide * SampleSide);
                    double borderRatio = borderTotal > 0 ? (borderOpaque / (double)borderTotal) : 0.0;

                    if (opaqueRatio >= 0.58 && borderRatio >= 0.42 && borderOpaque > 0)
                    {
                        // Solid tile/squircle icon: separate inner symbol from background plate
                        int bgR = (int)(bR / borderOpaque);
                        int bgG = (int)(bG / borderOpaque);
                        int bgB = (int)(bB / borderOpaque);

                        double[,] diffs = new double[SampleSide, SampleSide];
                        int fgCells = 0;
                        long fgR = 0, fgG = 0, fgB = 0;
                        for (int y = 0; y < SampleSide; y++)
                        {
                            for (int x = 0; x < SampleSide; x++)
                            {
                                Color c = px[y, x];
                                if (c.A <= 48) continue;
                                double dr = c.R - bgR, dg = c.G - bgG, db = c.B - bgB;
                                double d = Math.Sqrt(2.0 * dr * dr + 4.0 * dg * dg + 3.0 * db * db);
                                diffs[y, x] = d;
                                if (d >= 72.0)
                                {
                                    fgCells++;
                                    fgR += c.R; fgG += c.G; fgB += c.B;
                                }
                            }
                        }

                        // Choose the more chromatic color between plate and inner glyph
                        Color plateCol = Color.FromArgb(bgR, bgG, bgB);
                        Color fgCol = fgCells > 0 ? Color.FromArgb((int)(fgR / fgCells), (int)(fgG / fgCells), (int)(fgB / fgCells)) : vivid;
                        vivid = PickMoreVivid(plateCol, fgCol, vivid);

                        if (fgCells >= 42 && fgCells <= 1250)
                        {
                            for (int y = 0; y < SampleSide; y++)
                            {
                                for (int x = 0; x < SampleSide; x++)
                                {
                                    int gr = Offset + y, gc = Offset + x;
                                    if (Math.Sqrt((gr - 31.5) * (gr - 31.5) + (gc - 31.5) * (gc - 31.5)) > 24.0) continue;
                                    double d = diffs[y, x];
                                    if (d >= 52.0)
                                    {
                                        int cov = (int)Math.Round(Math.Min(15.0, 4.0 + (d - 52.0) / 22.0));
                                        grid[gr, gc] = (byte)Math.Max(4, Math.Min(15, cov));
                                    }
                                }
                            }
                        }
                        else
                        {
                            CarveLuminanceHalftone(px, grid);
                        }
                    }
                    else
                    {
                        // Transparent-background shaped icon
                        for (int y = 0; y < SampleSide; y++)
                        {
                            for (int x = 0; x < SampleSide; x++)
                            {
                                int gr = Offset + y, gc = Offset + x;
                                if (Math.Sqrt((gr - 31.5) * (gr - 31.5) + (gc - 31.5) * (gc - 31.5)) > 24.5) continue;
                                Color c = px[y, x];
                                if (c.A <= 36) continue;
                                double lum = (0.299 * c.R + 0.587 * c.G + 0.114 * c.B) / 255.0;
                                double edge = LocalContrast(px, x, y);
                                double weight = (c.A / 255.0) * (0.52 + 0.48 * Math.Max(lum, edge));
                                // Carve dark internal seams slightly so inner rings/eyes stay sharp
                                if (lum < 0.16 && edge > 0.25) weight *= 0.25;
                                int cov = (int)Math.Round(weight * 15.0);
                                if (cov >= 2) grid[gr, gc] = (byte)Math.Min(15, cov);
                            }
                        }
                    }
                }

                EnsureBalancedDensity(grid, appName);
                Color boosted = isMonochrome ? Color.FromArgb(220, 228, 245) : BoostForAmoled(vivid);
                int rgb565 = (((boosted.R * 31 + 127) / 255) << 11) |
                             (((boosted.G * 63 + 127) / 255) << 5) |
                             ((boosted.B * 31 + 127) / 255);

                return new AppIconProfile
                {
                    Key = key,
                    AppName = appName,
                    IconDataUrl = dataUrl,
                    MaskB64 = EncodeNibbleGrid(grid),
                    AccentRgb565 = rgb565,
                    AccentHex = $"#{boosted.R:X2}{boosted.G:X2}{boosted.B:X2}"
                };
            }
        }

        private static void CarveLuminanceHalftone(Color[,] px, byte[,] grid)
        {
            for (int y = 0; y < SampleSide; y++)
            {
                for (int x = 0; x < SampleSide; x++)
                {
                    int gr = Offset + y, gc = Offset + x;
                    if (Math.Sqrt((gr - 31.5) * (gr - 31.5) + (gc - 31.5) * (gc - 31.5)) > 21.5) continue;
                    Color c = px[y, x];
                    if (c.A <= 48) continue;
                    double edge = LocalContrast(px, x, y);
                    double lum = (0.299 * c.R + 0.587 * c.G + 0.114 * c.B) / 255.0;
                    int cov = (int)Math.Round((0.35 + 0.65 * Math.Max(edge * 1.6, lum)) * 14.0);
                    if (cov >= 3) grid[gr, gc] = (byte)Math.Min(15, cov);
                }
            }
        }

        private static double LocalContrast(Color[,] px, int x, int y)
        {
            int x0 = Math.Max(0, x - 1), x1 = Math.Min(SampleSide - 1, x + 1);
            int y0 = Math.Max(0, y - 1), y1 = Math.Min(SampleSide - 1, y + 1);
            Color cx0 = px[y, x0], cx1 = px[y, x1], cy0 = px[y0, x], cy1 = px[y1, x];
            double gx = Math.Abs(cx1.R - cx0.R) + Math.Abs(cx1.G - cx0.G) + Math.Abs(cx1.B - cx0.B);
            double gy = Math.Abs(cy1.R - cy0.R) + Math.Abs(cy1.G - cy0.G) + Math.Abs(cy1.B - cy0.B);
            return Math.Min(1.0, (gx + gy) / 520.0);
        }

        private static void EnsureBalancedDensity(byte[,] grid, string appName)
        {
            int active = 0;
            for (int r = 0; r < GridSide; r++)
                for (int c = 0; c < GridSide; c++)
                    if (grid[r, c] > 0) active++;

            if (active < 40)
            {
                using (Bitmap mono = RenderFallbackMonogram(appName))
                {
                    for (int y = 0; y < SampleSide; y++)
                    {
                        for (int x = 0; x < SampleSide; x++)
                        {
                            int sx = x * mono.Width / SampleSide;
                            int sy = y * mono.Height / SampleSide;
                            Color c = mono.GetPixel(sx, sy);
                            if (c.R > 180)
                                grid[Offset + y, Offset + x] = 13;
                        }
                    }
                }
            }
            else if (active > 780)
            {
                // Thin checkerboard slightly on low-coverage interior to keep crisp individual dots
                for (int r = 0; r < GridSide; r++)
                {
                    for (int c = 0; c < GridSide; c++)
                    {
                        if (grid[r, c] > 0 && grid[r, c] < 10 && ((r + c) % 2 == 1))
                            grid[r, c] = 0;
                    }
                }
            }
        }

        private static Bitmap RenderFallbackMonogram(string appName)
        {
            var bmp = new Bitmap(64, 64, PixelFormat.Format32bppArgb);
            string ch = !string.IsNullOrWhiteSpace(appName) ? appName.Trim().Substring(0, 1).ToUpperInvariant() : "•";
            int hash = Math.Abs((appName ?? "app").GetHashCode());
            Color[] palette = {
                Color.FromArgb(124, 140, 248),
                Color.FromArgb(229, 142, 107),
                Color.FromArgb(27, 217, 116),
                Color.FromArgb(14, 165, 233),
                Color.FromArgb(245, 158, 11)
            };
            Color bg = palette[hash % palette.Length];
            using (Graphics g = Graphics.FromImage(bmp))
            {
                g.SmoothingMode = SmoothingMode.AntiAlias;
                g.Clear(Color.Transparent);
                using (Brush b = new SolidBrush(bg))
                    g.FillEllipse(b, 4, 4, 56, 56);
                using (Font f = new Font("Microsoft YaHei UI", 26f, FontStyle.Bold, GraphicsUnit.Pixel))
                {
                    var sf = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
                    g.DrawString(ch, f, Brushes.White, new RectangleF(0, 1, 64, 64), sf);
                }
            }
            return bmp;
        }

        private static string EncodeThumbnailDataUrl(Bitmap bmp)
        {
            using (Bitmap thumb = new Bitmap(32, 32, PixelFormat.Format32bppArgb))
            {
                using (Graphics g = Graphics.FromImage(thumb))
                {
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.SmoothingMode = SmoothingMode.HighQuality;
                    g.DrawImage(bmp, new Rectangle(0, 0, 32, 32));
                }
                using (var ms = new MemoryStream())
                {
                    thumb.Save(ms, ImageFormat.Png);
                    return "data:image/png;base64," + Convert.ToBase64String(ms.ToArray());
                }
            }
        }

        private static Color ExtractVividColor(Bitmap bmp, string appName, out bool monochrome)
        {
            double wSum = 0, rSum = 0, gSum = 0, bSum = 0;
            int stepX = Math.Max(1, bmp.Width / 24);
            int stepY = Math.Max(1, bmp.Height / 24);
            for (int y = 0; y < bmp.Height; y += stepY)
            {
                for (int x = 0; x < bmp.Width; x += stepX)
                {
                    Color c = bmp.GetPixel(x, y);
                    if (c.A < 56) continue;
                    RgbToHsv(c, out _, out double sat, out double val);
                    if (sat > 0.16 && val > 0.18)
                    {
                        double w = Math.Pow(sat, 1.3) * val * (c.A / 255.0);
                        wSum += w;
                        rSum += c.R * w;
                        gSum += c.G * w;
                        bSum += c.B * w;
                    }
                }
            }
            if (wSum > 0.35)
            {
                monochrome = false;
                return Color.FromArgb((int)(rSum / wSum), (int)(gSum / wSum), (int)(bSum / wSum));
            }
            monochrome = true;
            return Color.FromArgb(220, 228, 245);
        }

        private static Color PickMoreVivid(Color a, Color b, Color fallback)
        {
            RgbToHsv(a, out _, out double sa, out double va);
            RgbToHsv(b, out _, out double sb, out double vb);
            double scoreA = sa * va;
            double scoreB = sb * vb;
            if (scoreA < 0.08 && scoreB < 0.08) return fallback;
            return scoreA >= scoreB ? a : b;
        }

        private static Color BoostForAmoled(Color c)
        {
            RgbToHsv(c, out double h, out double s, out double v);
            s = Math.Max(0.46, Math.Min(0.92, s * 1.12));
            v = Math.Max(0.82, Math.Min(1.0, v * 1.15));
            return HsvToRgb(h, s, v);
        }

        private static void RgbToHsv(Color c, out double h, out double s, out double v)
        {
            double r = c.R / 255.0, g = c.G / 255.0, b = c.B / 255.0;
            double max = Math.Max(r, Math.Max(g, b)), min = Math.Min(r, Math.Min(g, b));
            double d = max - min;
            v = max;
            s = max <= 0.0001 ? 0 : d / max;
            if (d <= 0.0001) { h = 0; return; }
            if (max == r) h = 60.0 * (((g - b) / d) % 6.0);
            else if (max == g) h = 60.0 * (((b - r) / d) + 2.0);
            else h = 60.0 * (((r - g) / d) + 4.0);
            if (h < 0) h += 360.0;
        }

        private static Color HsvToRgb(double h, double s, double v)
        {
            double c = v * s;
            double x = c * (1.0 - Math.Abs(((h / 60.0) % 2.0) - 1.0));
            double m = v - c;
            double r1, g1, b1;
            if (h < 60) { r1 = c; g1 = x; b1 = 0; }
            else if (h < 120) { r1 = x; g1 = c; b1 = 0; }
            else if (h < 180) { r1 = 0; g1 = c; b1 = x; }
            else if (h < 240) { r1 = 0; g1 = x; b1 = c; }
            else if (h < 300) { r1 = x; g1 = 0; b1 = c; }
            else { r1 = c; g1 = 0; b1 = x; }
            return Color.FromArgb(
                Math.Max(0, Math.Min(255, (int)Math.Round((r1 + m) * 255))),
                Math.Max(0, Math.Min(255, (int)Math.Round((g1 + m) * 255))),
                Math.Max(0, Math.Min(255, (int)Math.Round((b1 + m) * 255))));
        }

        private static string EncodeNibbleGrid(byte[,] grid)
        {
            byte[] buf = new byte[2048];
            int idx = 0;
            for (int r = 0; r < GridSide; r++)
            {
                for (int c = 0; c < GridSide; c += 2)
                {
                    int hi = grid[r, c] & 0x0F;
                    int lo = grid[r, c + 1] & 0x0F;
                    buf[idx++] = (byte)((hi << 4) | lo);
                }
            }
            return Convert.ToBase64String(buf);
        }
    }

    internal static class Program
    {
        private const string SingleInstanceMutexName = @"Local\TuyaOpen.iScreen.Desktop.Singleton";

        [STAThread]
        private static int Main(string[] args)
        {
            if (args != null && args.Length > 0)
            {
                if (args[0] == "--audio-service")
                    return VirtualMicServiceHost.RunService();
                if (args[0] == "--provision-audio")
                    return VirtualMicProvisioner.RunElevatedProvision();
                if (args[0] == "--uninstall-audio")
                    return VirtualMicProvisioner.RunElevatedUninstall();
            }

            Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            Mutex mutex = new Mutex(true, SingleInstanceMutexName, out bool createdNew);
            if (!createdNew)
            {
                BringExistingWindowToFront();
                mutex.Dispose();
                return 0;
            }

            try
            {
                using (var win = new TrayWindow(args))
                {
                    Application.Run(win);
                }
                return 0;
            }
            finally
            {
                try { mutex.ReleaseMutex(); } catch { }
                mutex.Dispose();
            }
        }

        private static void BringExistingWindowToFront()
        {
            try
            {
                int myPid = Environment.ProcessId;
                foreach (Process p in Process.GetProcessesByName("iScreen"))
                {
                    if (p.Id != myPid && p.MainWindowHandle != IntPtr.Zero)
                    {
                        NativeMethods.SetForegroundWindow(p.MainWindowHandle);
                        break;
                    }
                }
            }
            catch { }
        }
    }

    internal sealed class TrayWindow : Form
    {
        private const string AutoStartRegKey = @"Software\Microsoft\Windows\CurrentVersion\Run";
        private const string AutoStartValueName = "iScreen";
        private const string VirtualHost = "iscreen.app.local";

        private string ApiKeyValue = "";
        private string PairingValue = "";
        private string PythonPath = "";
        private string WorkerPath = "";
        private bool autoModeByScreen = true;
        private string manualMode = "sys_mic"; // "sys_mic" | "wake_word"
        private string effectiveMode = "sys_mic";
        private string micEndpointName = "";
        private bool micCapturing;
        private bool micDriverReady;
        private bool micProvisioning;
        private string StatusText = "就绪 · 连接 USB 圆屏后点击「启动服务」";
        private Process ServiceProcess;

        private StreamWriter serviceInput;
        private Process discovery;
        private bool discovering;
        private bool stopping;
        private bool exiting;
        private bool allowClose;
        private bool paired;
        private bool settingsUnreadable;
        private bool autoStartSilent;
        private string[] activeSecrets = Array.Empty<string>();

        private readonly string baseDirectory = AppContext.BaseDirectory;
        private readonly string settingsPath;
        private readonly string webViewProfileDir;
        private readonly string uiFolder;

        private readonly UISettings uiSettings = new UISettings();
        private string themeMode = "system";
        private string seedId = "system";
        private bool notificationsPaused;
        private bool displayAwake = true;
        private bool sessionUnlocked = true;
        private IntPtr powerNotifyHandle = IntPtr.Zero;
        private string notifPermStatus = "checking";
        private string deviceBadge = "正在检测 USB 圆屏…";
        private readonly List<string> usbPorts = new List<string>();
        private readonly HashSet<string> disabledSources = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string, AppIconProfile> appIconProfiles = new Dictionary<string, AppIconProfile>(StringComparer.OrdinalIgnoreCase);
        private readonly List<RuleEntry> rules = new List<RuleEntry>();
        private readonly List<ActivityRecord> recentRecords = new List<ActivityRecord>();
        private readonly List<string> recentHitSummaries = new List<string>();
        private readonly List<Dictionary<string, object>> lastScannedItems = new List<Dictionary<string, object>>();
        private string latestPushedAppMask = "";
        private string latestPushedAppColor = "";
        private int ruleVersion = 1;
        private string voiceMetricsText = "语音待机 · 16 kHz 单声道 PCM · DeepSeek ASR / Stella TTS";

        private static readonly HttpClient BalanceHttp = CreateBalanceHttpClient();
        private string dsBalanceStatus = "idle";
        private bool dsBalanceAvailable;
        private string dsBalanceDisplay = "";
        private string dsBalanceDetail = "";
        private string dsBalanceUpdatedAt = "";
        private DateTime dsBalanceLastSuccessUtc = DateTime.MinValue;
        private int dsBalanceRequestSeq;

        private readonly NotifyIcon tray = new NotifyIcon();
        private readonly ToolStripMenuItem trayRun = new ToolStripMenuItem("启动服务");
        private readonly ToolStripMenuItem trayStop = new ToolStripMenuItem("停止服务");
        private WebView2 mainWebView;
        private CoreWebView2Environment sharedWebEnv;
        private Form flyoutForm;
        private WebView2 flyoutWebView;
        private readonly System.Windows.Forms.Timer scanTimer = new System.Windows.Forms.Timer();
        private readonly System.Windows.Forms.Timer micPollTimer = new System.Windows.Forms.Timer();
        private bool scanBusy;
        private bool snapshotPrimed;
        private bool startupCompleted;

        public TrayWindow(string[] args)
        {
            Text = "iScreen";
            try
            {
                string exePath = Environment.ProcessPath;
                Icon = (!string.IsNullOrEmpty(exePath) && File.Exists(exePath))
                    ? (Icon.ExtractAssociatedIcon(exePath) ?? SystemIcons.Application)
                    : SystemIcons.Application;
            }
            catch { Icon = SystemIcons.Application; }

            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.CenterScreen;
            Rectangle workArea = Screen.PrimaryScreen.WorkingArea;
            Size desired = LogicalToDeviceUnits(new Size(900, 490));
            Size = new Size(Math.Min(desired.Width, workArea.Width - 40), Math.Min(desired.Height, workArea.Height - 40));
            MinimumSize = LogicalToDeviceUnits(new Size(780, 460));

            PythonPath = ResolveDefaultPythonPath();
            WorkerPath = ResolveDefaultWorkerPath();

            string localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            settingsPath = Path.Combine(localAppData, "iScreen", "desktop-settings.bin");
            webViewProfileDir = Path.Combine(localAppData, "iScreen", "webview2-profile");

            for (int i = 0; i < args.Length; i++)
            {
                if (args[i] == "--autostart") { autoStartSilent = true; continue; }
                if (i + 1 >= args.Length) break;
                if (args[i] == "--python") PythonPath = args[++i];
                else if (args[i] == "--worker") WorkerPath = args[++i];
                else if (args[i] == "--settings") settingsPath = Path.GetFullPath(args[++i]);
            }

            SeedDefaultRules();
            LoadSettings();
            uiFolder = PrepareSharedUiFolder(localAppData);

            bool darkNow = IsEffectiveDark();
            BackColor = darkNow ? Color.FromArgb(16, 17, 22) : Color.FromArgb(244, 243, 247);

            if (autoStartSilent)
            {
                ShowInTaskbar = false;
                WindowState = FormWindowState.Minimized;
            }
            else
            {
                ShowInTaskbar = true;
                MaximizedBounds = workArea;
            }

            SetupMainWebView(darkNow);
            SetupSystemTray();

            scanTimer.Interval = 3500;
            scanTimer.Tick += async delegate { await ScanWindowsNotificationsAsync(); };

            micPollTimer.Interval = 1200;
            micPollTimer.Tick += delegate { PollVirtualMicState(); };
            micPollTimer.Start();
            PollVirtualMicState();

            SystemEvents.UserPreferenceChanged += OnUserPreferenceChanged;
            SystemEvents.SessionSwitch += OnSessionSwitch;
            SubscribeWinRtNotificationEvents();

            FormClosing += delegate(object s, FormClosingEventArgs e)
            {
                if (!allowClose)
                {
                    e.Cancel = true;
                    if (e.CloseReason == CloseReason.WindowsShutDown || e.CloseReason == CloseReason.TaskManagerClosing)
                    {
                        var _ = ExitApp();
                    }
                    else
                    {
                        HideToTray();
                    }
                }
            };

            Shown += async delegate
            {
                NativeMethods.ApplyWin11WindowChrome(Handle, IsEffectiveDark());
                if (autoStartSilent)
                {
                    HideToTray();
                }
                else
                {
                    BringWindowFront();
                }
                await EnsureStartupInitializedAsync();
            };

            UpdateTrayControls();
        }

        protected override CreateParams CreateParams
        {
            get
            {
                var cp = base.CreateParams;
                cp.Style |= 0x00020000; // WS_MINIMIZEBOX
                return cp;
            }
        }

        protected override void OnHandleCreated(EventArgs e)
        {
            base.OnHandleCreated(e);
            NativeMethods.ApplyWin11WindowChrome(Handle, IsEffectiveDark());
        }

        private string ResolveDefaultPythonPath()
        {
            string envPy = Environment.GetEnvironmentVariable("ISCREEN_PYTHON");
            if (!string.IsNullOrWhiteSpace(envPy)) return envPy.Trim();

            var candidates = new List<string>();
            string userProfile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            if (!string.IsNullOrEmpty(userProfile))
            {
                candidates.Add(Path.Combine(userProfile, "TuyaOpenIDE", "TuyaOpenSDK", ".venv", "Scripts", "python.exe"));
            }

            DirectoryInfo dir = new DirectoryInfo(baseDirectory);
            for (int depth = 0; depth < 6 && dir != null; depth++, dir = dir.Parent)
            {
                candidates.Add(Path.Combine(dir.FullName, ".venv", "Scripts", "python.exe"));
                candidates.Add(Path.Combine(dir.FullName, "source", "host", ".venv", "Scripts", "python.exe"));
            }

            foreach (string candidate in candidates)
            {
                if (File.Exists(candidate)) return candidate;
            }

            string pathEnv = Environment.GetEnvironmentVariable("PATH") ?? "";
            string storeStubFallback = null;
            foreach (string rawDir in pathEnv.Split(Path.PathSeparator))
            {
                string trimmed = rawDir.Trim().Trim('"');
                if (string.IsNullOrEmpty(trimmed)) continue;
                try
                {
                    string py = Path.Combine(trimmed, "python.exe");
                    if (!File.Exists(py)) continue;
                    if (py.IndexOf(@"\Microsoft\WindowsApps\", StringComparison.OrdinalIgnoreCase) >= 0)
                    {
                        storeStubFallback ??= py;
                        continue;
                    }
                    return py;
                }
                catch { }
            }

            return storeStubFallback ?? "python.exe";
        }

        private string ResolveDefaultWorkerPath()
        {
            string envHost = Environment.GetEnvironmentVariable("ISCREEN_HOST_PATH");
            if (!string.IsNullOrWhiteSpace(envHost))
            {
                string fromEnv = Path.Combine(envHost.Trim(), "desktop_worker.py");
                if (File.Exists(fromEnv)) return Path.GetFullPath(fromEnv);
            }

            DirectoryInfo dir = new DirectoryInfo(baseDirectory);
            for (int depth = 0; depth < 6 && dir != null; depth++, dir = dir.Parent)
            {
                string direct = Path.Combine(dir.FullName, "desktop_worker.py");
                if (File.Exists(direct)) return direct;
                string nested = Path.Combine(dir.FullName, "source", "host", "desktop_worker.py");
                if (File.Exists(nested)) return nested;
            }

            return Path.GetFullPath(Path.Combine(baseDirectory, "..", "..", "desktop_worker.py"));
        }

        private string PrepareSharedUiFolder(string localAppData)
        {
            string devShared = Path.GetFullPath(Path.Combine(baseDirectory, "..", "..", "..", "shared", "ui"));
            if (File.Exists(Path.Combine(devShared, "index.html")) &&
                File.Exists(Path.Combine(devShared, "styles.css")) &&
                File.Exists(Path.Combine(devShared, "app.js")))
            {
                return devShared;
            }

            string cacheDir = Path.Combine(localAppData, "iScreen", "ui-assets");
            Directory.CreateDirectory(cacheDir);
            ExtractEmbeddedAsset("ui.index.html", Path.Combine(cacheDir, "index.html"));
            ExtractEmbeddedAsset("ui.styles.css", Path.Combine(cacheDir, "styles.css"));
            ExtractEmbeddedAsset("ui.app.js", Path.Combine(cacheDir, "app.js"));
            return cacheDir;
        }

        private static void ExtractEmbeddedAsset(string resourceName, string targetPath)
        {
            using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream(resourceName))
            {
                if (s == null) return;
                using (FileStream fs = File.Create(targetPath))
                {
                    s.CopyTo(fs);
                }
            }
        }

        private void SetupMainWebView(bool darkNow)
        {
            mainWebView = new WebView2
            {
                Dock = DockStyle.Fill,
                DefaultBackgroundColor = darkNow ? Color.FromArgb(16, 17, 22) : Color.FromArgb(244, 243, 247)
            };
            Controls.Add(mainWebView);
            var _ = InitializeWebViewAsync(mainWebView, false);
        }

        private async Task InitializeWebViewAsync(WebView2 view, bool isFlyout)
        {
            try
            {
                if (sharedWebEnv == null)
                {
                    Directory.CreateDirectory(webViewProfileDir);
                    sharedWebEnv = await CoreWebView2Environment.CreateAsync(null, webViewProfileDir);
                }
                await view.EnsureCoreWebView2Async(sharedWebEnv);
                var core = view.CoreWebView2;
                core.Settings.AreDefaultContextMenusEnabled = false;
                core.Settings.AreBrowserAcceleratorKeysEnabled = false;
                core.Settings.IsStatusBarEnabled = false;
                core.Settings.IsZoomControlEnabled = false;
                core.SetVirtualHostNameToFolderMapping(VirtualHost, uiFolder, CoreWebView2HostResourceAccessKind.Allow);
                core.WebMessageReceived += OnWebMessageReceived;
                string url = isFlyout
                    ? $"https://{VirtualHost}/index.html?view=flyout"
                    : $"https://{VirtualHost}/index.html";
                core.Navigate(url);
            }
            catch (Exception ex)
            {
                SetStatus("界面初始化异常：" + ex.Message);
            }
        }

        private void SetupSystemTray()
        {
            var menu = new ContextMenuStrip();
            menu.Items.Add("打开主界面", null, delegate { OpenWindow(); });
            menu.Items.Add("快捷面板", null, delegate { ShowTrayFlyout(); });
            menu.Items.Add(new ToolStripSeparator());
            menu.Items.Add("电脑麦克风模式", null, delegate { SelectManualWorkMode("sys_mic"); });
            menu.Items.Add("「小智同学」唤醒模式", null, delegate { SelectManualWorkMode("wake_word"); });
            menu.Items.Add("跟随屏幕亮灭自动切换", null, delegate { HandleSetToggle("autoModeByScreen", true); });
            menu.Items.Add(new ToolStripSeparator());
            menu.Items.Add(trayRun);
            menu.Items.Add(trayStop);
            menu.Items.Add(new ToolStripSeparator());
            menu.Items.Add("退出", null, async delegate { await ExitApp(); });

            trayRun.Click += async delegate { await StartService(); };
            trayStop.Click += async delegate { await StopService(); };

            tray.Icon = Icon;
            tray.Text = "iScreen · 未启动";
            tray.ContextMenuStrip = menu;
            tray.Visible = true;
            tray.MouseClick += delegate(object s, MouseEventArgs e)
            {
                if (e.Button == MouseButtons.Left) ShowTrayFlyout();
            };
            tray.DoubleClick += delegate
            {
                CloseFlyout();
                OpenWindow();
            };
        }

        private void PollVirtualMicState()
        {
            if (exiting) return;
            var snap = VirtualMicClient.QueryStatus();
            bool ready = snap.DriverInstalled && snap.ServiceInstalled && snap.ServiceRunning && snap.ServiceUpToDate;
            string ep = snap.EndpointName ?? "";
            bool cap = snap.HostCapturing;
            if (ready != micDriverReady || ep != micEndpointName || cap != micCapturing)
            {
                micDriverReady = ready;
                micEndpointName = ep;
                micCapturing = cap;
                BroadcastUiState();
            }
        }

        private async Task EnsureVirtualMicReadyAsync(bool allowPrompt)
        {
            if (micProvisioning || exiting) return;
            var snap = VirtualMicClient.QueryStatus();
            if (snap.DriverInstalled && snap.ServiceInstalled)
            {
                if (!snap.ServiceRunning)
                {
                    await Task.Run(() => VirtualMicClient.TryStartInstalledService());
                    snap = VirtualMicClient.QueryStatus();
                }
                if (snap.DriverInstalled && snap.ServiceRunning && snap.ServiceUpToDate)
                {
                    PollVirtualMicState();
                    return;
                }
            }
            if (!allowPrompt) return;

            micProvisioning = true;
            SetStatus("正在自动配置内置 iScreen Microphone 虚拟麦克风驱动（仅首次需管理员确认）…");
            try
            {
                int code = await VirtualMicClient.RunProvisionElevatedAsync(IsHandleCreated ? Handle : IntPtr.Zero);
                if (code == 0)
                {
                    for (int i = 0; i < 25; i++)
                    {
                        await Task.Delay(200);
                        var after = VirtualMicClient.QueryStatus();
                        if (after.Attached || !string.IsNullOrEmpty(after.EndpointName))
                            break;
                    }
                    SetStatus("内置 iScreen Microphone 虚拟麦克风已自动配置完成，插上圆屏即可直接使用。");
                }
                else if (code == -2)
                {
                    SetStatus("已取消管理员授权；需要时可点击「自动启用驱动」完成一次性配置。");
                }
                else
                {
                    SetStatus($"内置麦克风驱动初始化返回代码 {code}，可点击「自动启用驱动」重试。");
                }
            }
            finally
            {
                micProvisioning = false;
                PollVirtualMicState();
                BroadcastUiState();
            }
        }

        private async Task EnsureStartupInitializedAsync()
        {
            if (startupCompleted || exiting) return;
            startupCompleted = true;
            RegisterDisplayPowerWatch();
            if (!string.IsNullOrWhiteSpace(ApiKeyValue))
            {
                var _bal = RefreshDeepSeekBalanceAsync(false);
            }
            await EnsureVirtualMicReadyAsync(!autoStartSilent);
            await ScanWindowsNotificationsAsync();
            await Discover();
            NativeMethods.TrimMemory();
            if (!string.IsNullOrWhiteSpace(ApiKeyValue))
            {
                var _ = StartService();
            }
        }

        private async void OnWebMessageReceived(object sender, CoreWebView2WebMessageReceivedEventArgs e)
        {
            try
            {
                using (JsonDocument doc = JsonDocument.Parse(e.WebMessageAsJson))
                {
                    JsonElement root = doc.RootElement;
                    if (root.ValueKind != JsonValueKind.Object) return;
                    string cmd = GetStr(root, "cmd");
                    switch (cmd)
                    {
                        case "ui_ready":
                            BroadcastUiState();
                            break;
                        case "fit_home_height":
                            if (WindowState == FormWindowState.Normal && root.TryGetProperty("physicalHeight", out JsonElement phEl) && phEl.TryGetInt32(out int targetPh))
                            {
                                Rectangle wa = Screen.FromHandle(Handle).WorkingArea;
                                int clampedH = Math.Max(MinimumSize.Height, Math.Min(targetPh, wa.Height - 40));
                                if (Math.Abs(ClientSize.Height - clampedH) > 2)
                                {
                                    int delta = clampedH - ClientSize.Height;
                                    ClientSize = new Size(ClientSize.Width, clampedH);
                                    Top = Math.Max(wa.Top + 12, Top - delta / 2);
                                }
                            }
                            break;
                        case "fit_flyout_height":
                            if (flyoutForm != null && !flyoutForm.IsDisposed && root.TryGetProperty("physicalHeight", out JsonElement fphEl) && fphEl.TryGetInt32(out int targetFlyPh))
                            {
                                Rectangle wa = Screen.FromHandle(flyoutForm.Handle).WorkingArea;
                                int minFlyH = LogicalToDeviceUnits(180);
                                int clampedFlyH = Math.Max(minFlyH, Math.Min(targetFlyPh, wa.Height - 24));
                                if (Math.Abs(flyoutForm.ClientSize.Height - clampedFlyH) > 2)
                                {
                                    flyoutForm.ClientSize = new Size(flyoutForm.ClientSize.Width, clampedFlyH);
                                    flyoutForm.Top = Math.Max(wa.Top + 10, wa.Bottom - flyoutForm.Height - 12);
                                }
                            }
                            break;
                        case "window_drag":
                            NativeMethods.ReleaseCapture();
                            NativeMethods.SendMessage(Handle, NativeMethods.WM_NCLBUTTONDOWN, NativeMethods.HTCAPTION, 0);
                            break;
                        case "window_min":
                            WindowState = FormWindowState.Minimized;
                            break;
                        case "window_max":
                            MaximizedBounds = Screen.FromHandle(Handle).WorkingArea;
                            WindowState = WindowState == FormWindowState.Maximized
                                ? FormWindowState.Normal
                                : FormWindowState.Maximized;
                            break;
                        case "window_close":
                            HideToTray();
                            break;
                        case "open_settings":
                            CloseFlyout();
                            OpenWindow();
                            break;
                        case "exit_app":
                            CloseFlyout();
                            await ExitApp();
                            break;
                        case "start_service":
                            await StartService();
                            break;
                        case "stop_service":
                            await StopService();
                            break;
                        case "discover_usb":
                            await Discover();
                            break;
                        case "select_work_mode":
                            SelectManualWorkMode(GetStr(root, "mode"));
                            break;
                        case "set_toggle":
                            HandleSetToggle(GetStr(root, "key"), GetBool(root, "value", false));
                            break;
                        case "request_notif_perm":
                            await RequestWinRtNotificationAccessAsync();
                            break;
                        case "provision_mic_driver":
                            await EnsureVirtualMicReadyAsync(true);
                            break;
                        case "register_sparse_msix":
                            LaunchSparseMsixRegistration();
                            break;
                        case "scan_notifs":
                            await ScanWindowsNotificationsAsync();
                            break;
                        case "toggle_source":
                            string srcId = GetStr(root, "sourceId");
                            bool srcEnabled = GetBool(root, "enabled", true);
                            if (!string.IsNullOrEmpty(srcId))
                            {
                                if (srcEnabled) disabledSources.Remove(srcId);
                                else disabledSources.Add(srcId);
                                ruleVersion++;
                                SaveSettingsSilent();
                                PushLiveConfig();
                                BroadcastUiState();
                            }
                            break;
                        case "add_rule":
                            string rText = GetStr(root, "text").Trim();
                            if (rText.Length > 0)
                            {
                                rules.Add(new RuleEntry
                                {
                                    Id = "r-" + Guid.NewGuid().ToString("N").Substring(0, 6),
                                    Text = rText,
                                    Enabled = true
                                });
                                ruleVersion++;
                                SaveSettingsSilent();
                                PushLiveConfig();
                                BroadcastUiState();
                            }
                            break;
                        case "toggle_rule":
                            string tId = GetStr(root, "id");
                            bool rOn = GetBool(root, "enabled", true);
                            foreach (var r in rules)
                            {
                                if (r.Id == tId) { r.Enabled = rOn; break; }
                            }
                            ruleVersion++;
                            SaveSettingsSilent();
                            PushLiveConfig();
                            BroadcastUiState();
                            break;
                        case "delete_rule":
                            string dId = GetStr(root, "id");
                            rules.RemoveAll(r => r.Id == dId);
                            ruleVersion++;
                            SaveSettingsSilent();
                            PushLiveConfig();
                            BroadcastUiState();
                            break;
                        case "save_credentials":
                            string newKey = GetStr(root, "apiKey").Trim();
                            string newPair = GetStr(root, "pairing").Trim();
                            if (!string.IsNullOrEmpty(newKey))
                            {
                                ApiKeyValue = newKey;
                                dsBalanceDisplay = "";
                                dsBalanceDetail = "";
                                dsBalanceUpdatedAt = "";
                                dsBalanceLastSuccessUtc = DateTime.MinValue;
                            }
                            if (!string.IsNullOrEmpty(newPair)) PairingValue = newPair;
                            SaveSettings();
                            if (!string.IsNullOrEmpty(newKey) || !string.IsNullOrWhiteSpace(ApiKeyValue))
                            {
                                var _bal = RefreshDeepSeekBalanceAsync(!string.IsNullOrEmpty(newKey));
                            }
                            break;
                        case "refresh_balance":
                            await RefreshDeepSeekBalanceAsync(GetBool(root, "force", true));
                            break;
                        case "set_theme":
                            themeMode = GetStr(root, "themeMode");
                            seedId = GetStr(root, "seedId");
                            if (string.IsNullOrEmpty(themeMode)) themeMode = "system";
                            if (string.IsNullOrEmpty(seedId)) seedId = "system";
                            bool dark = IsEffectiveDark();
                            BackColor = dark ? Color.FromArgb(16, 17, 22) : Color.FromArgb(244, 243, 247);
                            NativeMethods.ApplyWin11WindowChrome(Handle, dark);
                            if (flyoutForm != null && !flyoutForm.IsDisposed)
                                NativeMethods.ApplyWin11WindowChrome(flyoutForm.Handle, dark);
                            SaveSettingsSilent();
                            BroadcastUiState();
                            break;
                        case "trim_memory":
                            NativeMethods.TrimMemory();
                            BroadcastUiState();
                            break;
                    }
                }
            }
            catch { }
        }

        private string ComputeEffectiveMode()
        {
            if (autoModeByScreen)
                return (displayAwake && sessionUnlocked) ? "sys_mic" : "wake_word";
            return manualMode == "wake_word" ? "wake_word" : "sys_mic";
        }

        private void SelectManualWorkMode(string mode)
        {
            manualMode = (mode == "wake_word") ? "wake_word" : "sys_mic";
            autoModeByScreen = false;
            effectiveMode = manualMode;
            SetStatus(manualMode == "wake_word"
                ? "已手动切换至「小智同学」唤醒模式（自动判别已关闭）。"
                : "已手动切换至「电脑麦克风模式」：已关闭唤醒词并将圆屏作为系统麦克风（自动判别已关闭）。");
            SaveSettingsSilent();
            PushLiveConfig();
            BroadcastUiState();
        }

        private void HandleSetToggle(string key, bool value)
        {
            switch (key)
            {
                case "autoModeByScreen":
                    autoModeByScreen = value;
                    effectiveMode = ComputeEffectiveMode();
                    SetStatus(value
                        ? "已开启「根据屏幕亮灭自动切换模式」：" + (effectiveMode == "sys_mic" ? "当前亮屏直通电脑麦克风。" : "当前息屏启用「小智同学」唤醒。")
                        : "已关闭自动判别，保持当前手动模式。");
                    SaveSettingsSilent();
                    PushLiveConfig();
                    break;
                case "notificationsPaused":
                    notificationsPaused = value;
                    SetStatus(value ? "已开启纯享艺术免打扰：已暂停通知提醒上屏。" : "已恢复系统通知上屏提醒。");
                    SaveSettingsSilent();
                    PushLiveConfig();
                    break;
                case "autoStart":
                    SetWindowsAutoStart(value);
                    break;
            }
            BroadcastUiState();
        }

        private bool IsWindowsAutoStartEnabled()
        {
            try
            {
                using (RegistryKey rk = Registry.CurrentUser.OpenSubKey(AutoStartRegKey, false))
                {
                    string val = rk?.GetValue(AutoStartValueName) as string;
                    return !string.IsNullOrWhiteSpace(val);
                }
            }
            catch { return false; }
        }

        private void SetWindowsAutoStart(bool enable)
        {
            try
            {
                using (RegistryKey rk = Registry.CurrentUser.CreateSubKey(AutoStartRegKey, true))
                {
                    if (rk == null) return;
                    if (enable)
                    {
                        string exe = Environment.ProcessPath ?? Path.Combine(baseDirectory, "iScreen.exe");
                        rk.SetValue(AutoStartValueName, Quote(exe) + " --autostart");
                        SetStatus("已开启登录自动启动。");
                    }
                    else
                    {
                        rk.DeleteValue(AutoStartValueName, false);
                        SetStatus("已关闭登录自动启动。");
                    }
                }
            }
            catch (Exception ex)
            {
                SetStatus("设置开机启动失败：" + ex.Message);
            }
        }

        private void LaunchSparseMsixRegistration()
        {
            string script = Path.Combine(baseDirectory, "register-sparse-msix.ps1");
            if (File.Exists(script))
            {
                try
                {
                    Process.Start(new ProcessStartInfo("powershell.exe", "-NoProfile -ExecutionPolicy Bypass -File " + Quote(script))
                    {
                        UseShellExecute = true
                    });
                }
                catch (Exception ex)
                {
                    SetStatus("启动注册脚本失败：" + ex.Message);
                }
            }
            else
            {
                SetStatus("未找到 register-sparse-msix.ps1。");
            }
        }

        private void GetSystemThemeInfo(out string accentHex, out bool sysDark)
        {
            accentHex = "#0067C0";
            sysDark = false;
            try
            {
                var ac = uiSettings.GetColorValue(UIColorType.Accent);
                accentHex = $"#{ac.R:X2}{ac.G:X2}{ac.B:X2}";
                var bg = uiSettings.GetColorValue(UIColorType.Background);
                sysDark = (bg.R + bg.G + bg.B) < 384;
            }
            catch { }
        }

        private bool IsEffectiveDark()
        {
            GetSystemThemeInfo(out _, out bool sysDark);
            return themeMode == "dark" ? true : (themeMode == "light" ? false : sysDark);
        }

        private void BroadcastUiState()
        {
            if (exiting) return;
            if (InvokeRequired)
            {
                try { BeginInvoke(new Action(BroadcastUiState)); } catch { }
                return;
            }

            var appsList = new List<object>();
            foreach (var prof in appIconProfiles.Values)
            {
                appsList.Add(new Dictionary<string, object> {
                    { "key", prof.Key },
                    { "appName", prof.AppName },
                    { "iconDataUrl", prof.IconDataUrl },
                    { "accentHex", prof.AccentHex },
                    { "maskB64", prof.MaskB64 }
                });
            }

            GetSystemThemeInfo(out string sysAccentHex, out bool sysDark);
            var payload = new Dictionary<string, object>
            {
                { "type", "state" },
                { "state", new Dictionary<string, object>
                    {
                        { "running", ServiceProcess != null && !stopping },
                        { "stopping", stopping },
                        { "discovering", discovering },
                        { "usbPorts", usbPorts },
                        { "deviceBadge", deviceBadge },
                        { "statusText", StatusText },
                        { "paired", paired },
                        { "hasApiKey", !string.IsNullOrWhiteSpace(ApiKeyValue) },
                        { "autoModeByScreen", autoModeByScreen },
                        { "manualMode", manualMode },
                        { "effectiveMode", ComputeEffectiveMode() },
                        { "micEndpoint", micEndpointName },
                        { "micCapturing", micCapturing },
                        { "micDriverReady", micDriverReady },
                        { "micProvisioning", micProvisioning },
                        { "notificationsPaused", notificationsPaused },
                        { "autoStart", IsWindowsAutoStartEnabled() },
                        { "displayAwake", displayAwake },
                        { "sessionUnlocked", sessionUnlocked },
                        { "notifPermStatus", notifPermStatus },
                        { "discoveredApps", appsList },
                        { "liveNotifs", lastScannedItems },
                        { "disabledSources", new List<string>(disabledSources) },
                        { "rules", SerializeRules() },
                        { "ruleVersion", ruleVersion },
                        { "recentRecords", recentRecords },
                        { "recentHits", recentHitSummaries },
                        { "latestPushedAppMask", latestPushedAppMask },
                        { "latestPushedAppColor", latestPushedAppColor },
                        { "voiceMetrics", voiceMetricsText },
                        { "themeMode", themeMode },
                        { "seedId", seedId },
                        { "sysAccentHex", sysAccentHex },
                        { "sysDark", sysDark },
                        { "memoryInfo", FormatMemoryFootprint() },
                        { "dsBalanceStatus", dsBalanceStatus },
                        { "dsBalanceAvailable", dsBalanceAvailable },
                        { "dsBalanceDisplay", dsBalanceDisplay },
                        { "dsBalanceDetail", dsBalanceDetail },
                        { "dsBalanceUpdatedAt", dsBalanceUpdatedAt }
                    }
                }
            };

            string json = JsonSerializer.Serialize(payload);
            try { mainWebView?.CoreWebView2?.PostWebMessageAsJson(json); } catch { }
            try { flyoutWebView?.CoreWebView2?.PostWebMessageAsJson(json); } catch { }
        }

        private static HttpClient CreateBalanceHttpClient()
        {
            var handler = new HttpClientHandler
            {
                AllowAutoRedirect = false,
                AutomaticDecompression = DecompressionMethods.GZip | DecompressionMethods.Deflate
            };
            return new HttpClient(handler)
            {
                Timeout = TimeSpan.FromSeconds(8)
            };
        }

        private static string FormatCurrencyAmount(string currency, string amount)
        {
            string c = (currency ?? "").Trim().ToUpperInvariant();
            string val = string.IsNullOrWhiteSpace(amount) ? "0.00" : amount.Trim();
            if (c == "CNY" || c == "RMB") return "¥" + val;
            if (c == "USD") return "$" + val;
            return string.IsNullOrEmpty(c) ? val : (c + " " + val);
        }

        private async Task RefreshDeepSeekBalanceAsync(bool force)
        {
            if (exiting) return;
            string key = (ApiKeyValue ?? "").Trim();
            if (string.IsNullOrEmpty(key))
            {
                dsBalanceStatus = "unconfigured";
                dsBalanceAvailable = false;
                dsBalanceDisplay = "";
                dsBalanceDetail = "填写并保存 DeepSeek API Key 后将自动查询剩余余额";
                dsBalanceUpdatedAt = "";
                BroadcastUiState();
                return;
            }

            if (!force && dsBalanceStatus == "loading") return;
            if (!force && (dsBalanceStatus == "ok" || dsBalanceStatus == "empty") &&
                (DateTime.UtcNow - dsBalanceLastSuccessUtc).TotalSeconds < 60)
            {
                return;
            }

            int seq = ++dsBalanceRequestSeq;
            dsBalanceStatus = "loading";
            BroadcastUiState();

            try
            {
                using (var req = new HttpRequestMessage(HttpMethod.Get, "https://api.deepseek.com/user/balance"))
                {
                    req.Headers.Authorization = new AuthenticationHeaderValue("Bearer", key);
                    req.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/json"));
                    using (HttpResponseMessage resp = await BalanceHttp.SendAsync(req))
                    {
                        if (exiting || seq != dsBalanceRequestSeq) return;
                        int code = (int)resp.StatusCode;
                        if (code == 401)
                        {
                            dsBalanceStatus = "error";
                            dsBalanceAvailable = false;
                            dsBalanceDisplay = "--";
                            dsBalanceDetail = "DeepSeek API Key 无效或已撤销（HTTP 401）";
                            return;
                        }
                        if (code == 402)
                        {
                            dsBalanceStatus = "empty";
                            dsBalanceAvailable = false;
                            dsBalanceDisplay = "¥0.00";
                            dsBalanceDetail = "DeepSeek 账户余额不足（HTTP 402）";
                            dsBalanceUpdatedAt = DateTime.Now.ToString("HH:mm:ss");
                            dsBalanceLastSuccessUtc = DateTime.UtcNow;
                            return;
                        }
                        if (code == 429)
                        {
                            dsBalanceStatus = "error";
                            dsBalanceDetail = "查询过于频繁（HTTP 429），请稍后再试";
                            return;
                        }
                        if (!resp.IsSuccessStatusCode)
                        {
                            dsBalanceStatus = "error";
                            dsBalanceDetail = $"余额接口返回异常（HTTP {code}）";
                            return;
                        }

                        string body = await resp.Content.ReadAsStringAsync();
                        if (exiting || seq != dsBalanceRequestSeq) return;

                        using (JsonDocument doc = JsonDocument.Parse(body))
                        {
                            JsonElement root = doc.RootElement;
                            bool isAvail = GetBool(root, "is_available", false);
                            var mainParts = new List<string>();
                            var detailParts = new List<string>();

                            if (root.TryGetProperty("balance_infos", out JsonElement infos) && infos.ValueKind == JsonValueKind.Array)
                            {
                                foreach (JsonElement item in infos.EnumerateArray())
                                {
                                    if (item.ValueKind != JsonValueKind.Object) continue;
                                    string cur = GetStr(item, "currency");
                                    string total = GetStr(item, "total_balance");
                                    string topped = GetStr(item, "topped_up_balance");
                                    string granted = GetStr(item, "granted_balance");
                                    mainParts.Add(FormatCurrencyAmount(cur, total));
                                    string prefix = infos.GetArrayLength() > 1 && !string.IsNullOrEmpty(cur) ? (cur.ToUpperInvariant() + " ") : "";
                                    detailParts.Add($"{prefix}充值 {FormatCurrencyAmount(cur, topped)} · 赠送 {FormatCurrencyAmount(cur, granted)}");
                                }
                            }

                            dsBalanceAvailable = isAvail;
                            dsBalanceStatus = isAvail ? "ok" : "empty";
                            dsBalanceDisplay = mainParts.Count > 0 ? string.Join(" / ", mainParts) : (isAvail ? "可用" : "¥0.00");
                            dsBalanceDetail = detailParts.Count > 0
                                ? string.Join("  |  ", detailParts)
                                : (isAvail ? "账户状态正常（接口未返回币种明细）" : "当前账户无可用余额，请先充值");
                            dsBalanceUpdatedAt = DateTime.Now.ToString("HH:mm:ss");
                            dsBalanceLastSuccessUtc = DateTime.UtcNow;
                        }
                    }
                }
            }
            catch (TaskCanceledException)
            {
                if (exiting || seq != dsBalanceRequestSeq) return;
                dsBalanceStatus = "error";
                dsBalanceDetail = "余额查询超时，请检查网络后重试";
            }
            catch (JsonException)
            {
                if (exiting || seq != dsBalanceRequestSeq) return;
                dsBalanceStatus = "error";
                dsBalanceDetail = "余额返回数据解析失败";
            }
            catch
            {
                if (exiting || seq != dsBalanceRequestSeq) return;
                dsBalanceStatus = "error";
                dsBalanceDetail = "无法连接 DeepSeek 接口，请检查网络设置";
            }
            finally
            {
                if (!exiting && seq == dsBalanceRequestSeq)
                {
                    BroadcastUiState();
                }
            }
        }

        private string FormatMemoryFootprint()
        {
            try
            {
                using (Process me = Process.GetCurrentProcess())
                {
                    double wsMb = me.WorkingSet64 / 1048576.0;
                    string workerPart = "后台未启动";
                    if (ServiceProcess != null && !ServiceProcess.HasExited)
                    {
                        ServiceProcess.Refresh();
                        workerPart = $"服务进程 {ServiceProcess.WorkingSet64 / 1048576.0:F1} MB";
                    }
                    return $"桌面端 {wsMb:F1} MB · {workerPart} · 已缓存 {appIconProfiles.Count} 个应用点阵图标";
                }
            }
            catch { return "运行正常"; }
        }

        private void ShowTrayFlyout()
        {
            if (flyoutForm != null && !flyoutForm.IsDisposed)
            {
                CloseFlyout();
                return;
            }
            bool dark = IsEffectiveDark();
            int visibleHits = Math.Max(1, Math.Min(4, recentHitSummaries.Count));
            int flyHeight = 230 + visibleHits * 24;
            Size flySize = LogicalToDeviceUnits(new Size(376, flyHeight));
            flyoutForm = new Form
            {
                FormBorderStyle = FormBorderStyle.None,
                ShowInTaskbar = false,
                TopMost = true,
                StartPosition = FormStartPosition.Manual,
                Size = flySize,
                BackColor = dark ? Color.FromArgb(16, 17, 22) : Color.FromArgb(250, 249, 253)
            };

            Rectangle wa = Screen.FromPoint(Cursor.Position).WorkingArea;
            Point cur = Cursor.Position;
            int fx = Math.Max(wa.Left + 10, Math.Min(cur.X - flySize.Width / 2, wa.Right - flySize.Width - 12));
            int fy = Math.Max(wa.Top + 10, wa.Bottom - flySize.Height - 12);
            flyoutForm.Location = new Point(fx, fy);

            flyoutWebView = new WebView2
            {
                Dock = DockStyle.Fill,
                DefaultBackgroundColor = flyoutForm.BackColor
            };
            flyoutForm.Controls.Add(flyoutWebView);
            flyoutForm.HandleCreated += delegate { NativeMethods.ApplyWin11WindowChrome(flyoutForm.Handle, dark); };
            flyoutForm.Deactivate += delegate { CloseFlyout(); };
            flyoutForm.Show();
            flyoutForm.Activate();
            var _ = InitializeWebViewAsync(flyoutWebView, true);
        }

        private void CloseFlyout()
        {
            if (flyoutForm != null)
            {
                Form f = flyoutForm;
                flyoutForm = null;
                flyoutWebView = null;
                if (!f.IsDisposed)
                {
                    f.Hide();
                    f.Dispose();
                }
            }
        }

        private void HideToTray()
        {
            CloseFlyout();
            ShowInTaskbar = false;
            Hide();
            try
            {
                if (mainWebView?.CoreWebView2 != null)
                {
                    _ = mainWebView.CoreWebView2.TrySuspendAsync();
                }
            }
            catch { }
            NativeMethods.TrimMemory();
        }

        private void OpenWindow()
        {
            ShowInTaskbar = true;
            Show();
            if (WindowState == FormWindowState.Minimized)
                WindowState = FormWindowState.Normal;
            BringWindowFront();
            BroadcastUiState();
        }

        private void BringWindowFront()
        {
            Activate();
            BringToFront();
            NativeMethods.SetForegroundWindow(Handle);
        }

        protected override void WndProc(ref Message m)
        {
            if (m.Msg == NativeMethods.WM_POWERBROADCAST &&
                m.WParam.ToInt32() == NativeMethods.PBT_POWERSETTINGCHANGE &&
                m.LParam != IntPtr.Zero)
            {
                var ps = Marshal.PtrToStructure<NativeMethods.POWERBROADCAST_SETTING>(m.LParam);
                if (ps.PowerSetting == NativeMethods.GUID_CONSOLE_DISPLAY_STATE)
                {
                    bool awake = ps.Data != 0;
                    if (displayAwake != awake)
                    {
                        displayAwake = awake;
                        SendWorkerCommand(new Dictionary<string, object> {
                            { "cmd", "host_power" },
                            { "display_awake", displayAwake },
                            { "session_unlocked", sessionUnlocked }
                        });
                        BroadcastUiState();
                    }
                }
            }
            base.WndProc(ref m);
        }

        private void RegisterDisplayPowerWatch()
        {
            if (powerNotifyHandle == IntPtr.Zero && IsHandleCreated)
            {
                Guid g = NativeMethods.GUID_CONSOLE_DISPLAY_STATE;
                powerNotifyHandle = NativeMethods.RegisterPowerSettingNotification(Handle, ref g, NativeMethods.DEVICE_NOTIFY_WINDOW_HANDLE);
            }
        }

        private void OnSessionSwitch(object sender, SessionSwitchEventArgs e)
        {
            if (e.Reason == SessionSwitchReason.SessionLock) sessionUnlocked = false;
            else if (e.Reason == SessionSwitchReason.SessionUnlock) sessionUnlocked = true;
            else return;

            SendWorkerCommand(new Dictionary<string, object> {
                { "cmd", "host_power" },
                { "display_awake", displayAwake },
                { "session_unlocked", sessionUnlocked }
            });
            BroadcastUiState();
        }

        private void OnUserPreferenceChanged(object sender, UserPreferenceChangedEventArgs e)
        {
            if (exiting) return;
            if (InvokeRequired)
            {
                try { BeginInvoke(new Action(delegate { NativeMethods.ApplyWin11WindowChrome(Handle, IsEffectiveDark()); BroadcastUiState(); })); }
                catch { }
                return;
            }
            NativeMethods.ApplyWin11WindowChrome(Handle, IsEffectiveDark());
            BroadcastUiState();
        }

        private void SubscribeWinRtNotificationEvents()
        {
            try
            {
                var listener = UserNotificationListener.Current;
                notifPermStatus = listener.GetAccessStatus().ToString();
                listener.NotificationChanged += delegate
                {
                    if (exiting || !IsHandleCreated) return;
                    try { BeginInvoke(new Action(async delegate { await ScanWindowsNotificationsAsync(); })); }
                    catch { }
                };
            }
            catch
            {
                notifPermStatus = "Unpackaged";
            }
        }

        private async Task<AppIconProfile> EnsureAppIconProfileAsync(UserNotification n, string appId, string appName)
        {
            string key = (!string.IsNullOrWhiteSpace(appId) ? appId : appName).Trim().ToLowerInvariant();
            if (string.IsNullOrEmpty(key)) key = "system-app";
            if (appIconProfiles.TryGetValue(key, out AppIconProfile existing))
                return existing;

            Bitmap bmp = null;
            try
            {
                var dispInfo = n.AppInfo?.DisplayInfo;
                if (dispInfo != null)
                {
                    var streamRef = dispInfo.GetLogo(new Windows.Foundation.Size(64, 64));
                    if (streamRef != null)
                    {
                        using (var ras = await streamRef.OpenReadAsync())
                        using (Stream netStream = ras.AsStreamForRead())
                        using (var ms = new MemoryStream())
                        {
                            await netStream.CopyToAsync(ms);
                            ms.Position = 0;
                            bmp = new Bitmap(ms);
                        }
                    }
                }
            }
            catch { bmp = null; }

            if (bmp == null && !string.IsNullOrWhiteSpace(appId) && File.Exists(appId))
            {
                try { bmp = Icon.ExtractAssociatedIcon(appId)?.ToBitmap(); }
                catch { bmp = null; }
            }

            try
            {
                AppIconProfile built = AppIconHalftoneExtractor.BuildFromBitmap(key, appName, bmp);
                appIconProfiles[key] = built;
                return built;
            }
            finally
            {
                bmp?.Dispose();
            }
        }

        private async Task ScanWindowsNotificationsAsync()
        {
            if (scanBusy || exiting) return;
            scanBusy = true;
            try
            {
                var listener = UserNotificationListener.Current;
                var access = listener.GetAccessStatus();
                notifPermStatus = access.ToString();
                if (access != UserNotificationListenerAccessStatus.Allowed)
                {
                    BroadcastUiState();
                    return;
                }
                var toasts = await listener.GetNotificationsAsync(NotificationKinds.Toast);
                lastScannedItems.Clear();
                var unsentIcons = new Dictionary<string, object>();

                int cap = Math.Min(36, toasts.Count);
                for (int i = 0; i < cap; i++)
                {
                    UserNotification n = toasts[i];
                    string appId = "";
                    string appName = "系统应用";
                    try
                    {
                        if (n.AppInfo != null)
                        {
                            appId = n.AppInfo.AppUserModelId ?? "";
                            if (n.AppInfo.DisplayInfo != null && !string.IsNullOrWhiteSpace(n.AppInfo.DisplayInfo.DisplayName))
                                appName = n.AppInfo.DisplayInfo.DisplayName;
                        }
                    }
                    catch { }

                    AppIconProfile iconProf = await EnsureAppIconProfileAsync(n, appId, appName);
                    if (ServiceProcess != null && !stopping && !iconProf.SentToWorker)
                    {
                        unsentIcons[iconProf.Key] = new Dictionary<string, object> {
                            { "mask_b64", iconProf.MaskB64 },
                            { "accent_rgb565", iconProf.AccentRgb565 }
                        };
                        if (!string.IsNullOrWhiteSpace(appName))
                        {
                            unsentIcons[appName.Trim().ToLowerInvariant()] = new Dictionary<string, object> {
                                { "mask_b64", iconProf.MaskB64 },
                                { "accent_rgb565", iconProf.AccentRgb565 }
                            };
                        }
                        iconProf.SentToWorker = true;
                    }

                    string title = "", subtitle = "", body = "";
                    try
                    {
                        NotificationBinding binding = n.Notification?.Visual?.GetBinding(KnownNotificationBindings.ToastGeneric);
                        if (binding != null)
                        {
                            var texts = binding.GetTextElements();
                            if (texts.Count > 0) title = texts[0].Text ?? "";
                            if (texts.Count > 1)
                            {
                                if (texts.Count >= 3) { subtitle = texts[1].Text ?? ""; body = texts[2].Text ?? ""; }
                                else { body = texts[1].Text ?? ""; }
                            }
                        }
                    }
                    catch { }

                    double epoch = (n.CreationTime.ToUniversalTime() - DateTimeOffset.UnixEpoch).TotalSeconds;
                    lastScannedItems.Add(new Dictionary<string, object> {
                        { "platform", "windows" },
                        { "app_id", appId },
                        { "app_name", appName },
                        { "os_notification_id", n.Id.ToString() },
                        { "title", title },
                        { "subtitle", subtitle },
                        { "body", body },
                        { "timestamp", epoch },
                        { "iconDataUrl", iconProf.IconDataUrl }
                    });
                }

                if (ServiceProcess != null && !stopping)
                {
                    bool primeFlag = !snapshotPrimed;
                    snapshotPrimed = true;
                    var cmdPayload = new Dictionary<string, object> {
                        { "cmd", "notifications_snapshot" },
                        { "prime", primeFlag },
                        { "items", lastScannedItems }
                    };
                    if (unsentIcons.Count > 0)
                        cmdPayload["app_icons"] = unsentIcons;
                    SendWorkerCommand(cmdPayload);
                }
                BroadcastUiState();
            }
            catch
            {
                notifPermStatus = "NeedsSparseMsixOrPermission";
                BroadcastUiState();
            }
            finally
            {
                scanBusy = false;
            }
        }

        private async Task RequestWinRtNotificationAccessAsync()
        {
            try
            {
                var access = await UserNotificationListener.Current.RequestAccessAsync();
                notifPermStatus = access.ToString();
                BroadcastUiState();
                if (access == UserNotificationListenerAccessStatus.Allowed)
                {
                    await ScanWindowsNotificationsAsync();
                    return;
                }
            }
            catch
            {
                notifPermStatus = "NeedsSparseMsix";
                BroadcastUiState();
            }
            try { Process.Start(new ProcessStartInfo("ms-settings:privacy-notifications") { UseShellExecute = true }); }
            catch { }
        }

        private void SeedDefaultRules()
        {
            rules.Clear();
            rules.Add(new RuleEntry { Id = "im-direct", Text = "当收到联系人私聊、群聊重要提及或需要及时回复的即时消息时提醒我，忽略营销广告与公众号推文", Enabled = true });
            rules.Add(new RuleEntry { Id = "task-finish", Text = "当后台构建、开发工具或长耗时任务完成、异常中断或等待确认时提醒我", Enabled = true });
            rules.Add(new RuleEntry { Id = "schedule-alert", Text = "当日程会议即将开始或出现重要系统告警时提醒我，忽略软件更新促销与普通后台同步提示", Enabled = true });
        }

        private List<Dictionary<string, object>> SerializeRules()
        {
            var list = new List<Dictionary<string, object>>();
            foreach (var r in rules)
            {
                list.Add(new Dictionary<string, object> {
                    { "id", r.Id },
                    { "text", r.Text },
                    { "enabled", r.Enabled }
                });
            }
            return list;
        }

        private void LoadSettings()
        {
            try
            {
                if (!File.Exists(settingsPath)) return;
                byte[] clear = ProtectedData.Unprotect(File.ReadAllBytes(settingsPath), null, DataProtectionScope.CurrentUser);
                try
                {
                    using (JsonDocument doc = JsonDocument.Parse(Encoding.UTF8.GetString(clear)))
                    {
                        JsonElement data = doc.RootElement;
                        if (data.ValueKind != JsonValueKind.Object) return;
                        ApiKeyValue = GetStr(data, "api_key");
                        autoModeByScreen = GetBool(data, "auto_mode_by_screen", true);
                        string mm = GetStr(data, "manual_mode");
                        if (mm == "sys_mic" || mm == "wake_word") manualMode = mm;
                        effectiveMode = ComputeEffectiveMode();
                        string tm = GetStr(data, "theme_mode");
                        if (!string.IsNullOrEmpty(tm)) themeMode = tm;
                        string sd = GetStr(data, "seed_id");
                        if (!string.IsNullOrEmpty(sd)) seedId = sd;
                        notificationsPaused = false;

                        if (data.TryGetProperty("disabled_sources", out JsonElement disEl) && disEl.ValueKind == JsonValueKind.Array)
                        {
                            disabledSources.Clear();
                            foreach (JsonElement el in disEl.EnumerateArray())
                            {
                                string s = el.ToString();
                                if (!string.IsNullOrWhiteSpace(s)) disabledSources.Add(s);
                            }
                        }

                        if (data.TryGetProperty("rules", out JsonElement rulesEl) && rulesEl.ValueKind == JsonValueKind.Array)
                        {
                            var loaded = new List<RuleEntry>();
                            foreach (JsonElement rel in rulesEl.EnumerateArray())
                            {
                                if (rel.ValueKind != JsonValueKind.Object) continue;
                                string rText = GetStr(rel, "text");
                                if (string.IsNullOrWhiteSpace(rText)) continue;
                                string rId = GetStr(rel, "id");
                                loaded.Add(new RuleEntry
                                {
                                    Id = string.IsNullOrWhiteSpace(rId) ? Guid.NewGuid().ToString("N").Substring(0, 6) : rId,
                                    Text = rText,
                                    Enabled = GetBool(rel, "enabled", true)
                                });
                            }
                            if (loaded.Count > 0)
                            {
                                rules.Clear();
                                rules.AddRange(loaded);
                            }
                        }
                    }
                }
                finally
                {
                    Array.Clear(clear, 0, clear.Length);
                }
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException ||
                      error is CryptographicException || error is JsonException ||
                      error is ArgumentException || error is InvalidOperationException))
                    throw;
                settingsUnreadable = true;
            }
        }

        private void SaveSettings() => SaveSettingsCore(true);
        private void SaveSettingsSilent() => SaveSettingsCore(false);

        private void SaveSettingsCore(bool updateStatus)
        {
            string staging = settingsPath + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                var data = new Dictionary<string, object> {
                    { "api_key", ApiKeyValue.Trim() },
                    { "auto_mode_by_screen", autoModeByScreen },
                    { "manual_mode", manualMode },
                    { "theme_mode", themeMode },
                    { "seed_id", seedId },
                    { "notifications_paused", notificationsPaused },
                    { "disabled_sources", new List<string>(disabledSources) },
                    { "rules", SerializeRules() }
                };
                byte[] clear = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(data));
                byte[] encrypted;
                try { encrypted = ProtectedData.Protect(clear, null, DataProtectionScope.CurrentUser); }
                finally { Array.Clear(clear, 0, clear.Length); }

                Directory.CreateDirectory(Path.GetDirectoryName(settingsPath));
                File.WriteAllBytes(staging, encrypted);
                if (File.Exists(settingsPath)) File.Replace(staging, settingsPath, null);
                else File.Move(staging, settingsPath);

                settingsUnreadable = false;
                if (updateStatus)
                {
                    SetStatus(string.IsNullOrWhiteSpace(PairingValue)
                        ? "设置已加密保存。"
                        : "设置已加密保存，启动服务后将自动完成 BaoCode 配对。");
                }
                PushLiveConfig();
                BroadcastUiState();
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException || error is CryptographicException))
                    throw;
                if (updateStatus) SetStatus("保存失败，请检查当前账户权限。");
            }
            finally
            {
                try { if (File.Exists(staging)) File.Delete(staging); }
                catch { }
            }
        }

        private void PushLiveConfig()
        {
            if (ServiceProcess == null || stopping || serviceInput == null) return;
            SendWorkerCommand(new Dictionary<string, object> {
                { "cmd", "update_config" },
                { "auto_mode_by_screen", autoModeByScreen },
                { "manual_mode", manualMode },
                { "notifications_paused", notificationsPaused },
                { "disabled_sources", new List<string>(disabledSources) },
                { "rules", SerializeRules() }
            });
        }

        private void SendWorkerCommand(Dictionary<string, object> payload)
        {
            StreamWriter writer = serviceInput;
            if (ServiceProcess == null || stopping || writer == null) return;
            try
            {
                writer.WriteLine(JsonSerializer.Serialize(payload));
                writer.Flush();
            }
            catch { }
        }

        private void UpdateTrayControls()
        {
            bool idle = ServiceProcess == null && !discovering && !exiting;
            trayRun.Enabled = idle;
            trayStop.Enabled = ServiceProcess != null && !stopping && !exiting;
            BroadcastUiState();
        }

        private void SetStatus(string text)
        {
            foreach (string secret in activeSecrets)
            {
                if (!string.IsNullOrEmpty(secret))
                    text = text.Replace(secret, "[已隐藏]");
            }
            StatusText = text.Length > 500 ? text.Substring(0, 500) : text;
            BroadcastUiState();
        }

        private string ResolvePath(string value)
        {
            return Path.GetFullPath(Path.IsPathRooted(value) ? value : Path.Combine(baseDirectory, value));
        }

        private Process CreateWorker(bool discover)
        {
            string interpreter = ResolvePath(PythonPath.Trim());
            string script = ResolvePath(WorkerPath.Trim());
            if (!File.Exists(interpreter) || !File.Exists(script)) throw new FileNotFoundException();
            var info = new ProcessStartInfo
            {
                FileName = interpreter,
                Arguments = Quote(script) + (discover ? " --discover" : ""),
                WorkingDirectory = Path.GetDirectoryName(script),
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8
            };
            info.EnvironmentVariables["PYTHONIOENCODING"] = "utf-8";
            info.EnvironmentVariables["PYTHONUNBUFFERED"] = "1";
            return new Process { StartInfo = info };
        }

        private static string Quote(string value)
        {
            var result = new StringBuilder("\"");
            int slashes = 0;
            foreach (char c in value)
            {
                if (c == '\\') { slashes++; continue; }
                if (c == '"') { result.Append('\\', slashes * 2 + 1); result.Append(c); }
                else { result.Append('\\', slashes); result.Append(c); }
                slashes = 0;
            }
            result.Append('\\', slashes * 2);
            result.Append('"');
            return result.ToString();
        }

        private static async Task DrainErrors(Process process)
        {
            char[] buffer = new char[1024];
            try { while (await process.StandardError.ReadAsync(buffer, 0, buffer.Length).ConfigureAwait(false) > 0) { } }
            catch { }
        }

        private static async Task<string> ReadLineLimited(StreamReader reader)
        {
            var result = new StringBuilder();
            var one = new char[1];
            while (await reader.ReadAsync(one, 0, 1).ConfigureAwait(false) != 0)
            {
                if (one[0] == '\n') return result.ToString().TrimEnd('\r');
                if (result.Length >= 65536) throw new InvalidDataException();
                result.Append(one[0]);
            }
            return result.Length == 0 ? null : result.ToString();
        }

        private async Task Discover()
        {
            if (discovering || ServiceProcess != null || exiting) return;
            discovering = true;
            UpdateTrayControls();
            SetStatus("正在检测 USB 圆屏与配对状态…");
            Process process = null;
            try
            {
                process = CreateWorker(true);
                discovery = process;
                process.Start();
                process.StandardInput.Close();
                Task _ = DrainErrors(process);
                Task<string> output = ReadLineLimited(process.StandardOutput);
                if (await Task.WhenAny(output, Task.Delay(15000)) != output) throw new TimeoutException();
                string line = await output;
                if (line == null) throw new InvalidDataException();

                using (JsonDocument doc = JsonDocument.Parse(line))
                {
                    JsonElement data = doc.RootElement;
                    if (exiting) return;
                    paired = GetBool(data, "paired", false);
                    string ep = GetStr(data, "mic_endpoint");
                    if (!string.IsNullOrEmpty(ep)) micEndpointName = ep;
                    usbPorts.Clear();
                    if (data.TryGetProperty("ports", out JsonElement portsEl) && portsEl.ValueKind == JsonValueKind.Array)
                    {
                        foreach (JsonElement p in portsEl.EnumerateArray())
                        {
                            string pname = p.GetString();
                            if (!string.IsNullOrWhiteSpace(pname)) usbPorts.Add(pname);
                        }
                    }
                    string usbStatus = usbPorts.Count > 0
                        ? "已发现圆屏 USB 串口：" + string.Join(", ", usbPorts)
                        : "未检测到 USB 圆屏（请检查数据线连接）";
                    deviceBadge = usbStatus;
                    string settingsStatus = settingsUnreadable
                        ? "无法读取已保存凭据，请重新输入并保存。"
                        : (paired ? "已配对 BaoCode，点击启动服务即可运行。" : "配置 DeepSeek Key 后即可启动圆屏通知与艺术服务。");
                    SetStatus(usbStatus + Environment.NewLine + settingsStatus);
                }
            }
            catch (FileNotFoundException) { SetStatus("找不到 Python 环境或后台服务文件。"); }
            catch (Exception error) { if (!exiting) SetStatus("设备检测异常：" + error.Message); }
            finally
            {
                if (process != null) { KillOwned(process); process.Dispose(); }
                discovery = null;
                discovering = false;
                UpdateTrayControls();
            }
        }

        private async Task StartService()
        {
            if (ServiceProcess != null || discovering || exiting) return;
            if (string.IsNullOrWhiteSpace(ApiKeyValue))
            {
                SetStatus("请先在「云端与语音」页填写并保存 DeepSeek API Key。");
                OpenWindow();
                try { mainWebView?.CoreWebView2?.ExecuteScriptAsync("document.querySelector('[data-tab=\"cloud\"]')?.click();"); }
                catch { }
                return;
            }

            Process process = null;
            activeSecrets = new[] { PairingValue, ApiKeyValue };
            snapshotPrimed = false;
            foreach (var prof in appIconProfiles.Values)
                prof.SentToWorker = false;

            try
            {
                process = CreateWorker(false);
                process.Start();
                ServiceProcess = process;
                UpdateTrayControls();
                tray.Text = "iScreen · 运行中";
                SetStatus("正在连接圆屏服务…");
                Task _ = DrainErrors(process);
                serviceInput = new StreamWriter(process.StandardInput.BaseStream, new UTF8Encoding(false)) { AutoFlush = true };

                var config = new Dictionary<string, object> {
                    { "api_key", ApiKeyValue.Trim() },
                    { "pairing", PairingValue.Trim() },
                    { "auto_mode_by_screen", autoModeByScreen },
                    { "manual_mode", manualMode },
                    { "display_awake", displayAwake },
                    { "session_unlocked", sessionUnlocked },
                    { "notifications_paused", notificationsPaused },
                    { "disabled_sources", new List<string>(disabledSources) },
                    { "rules", SerializeRules() }
                };
                await serviceInput.WriteLineAsync(JsonSerializer.Serialize(config));
                await serviceInput.FlushAsync();
                config.Clear();

                await ScanWindowsNotificationsAsync();
                scanTimer.Start();
                NativeMethods.TrimMemory();
                await WatchService(process);
            }
            catch (FileNotFoundException) { SetStatus("找不到 Python 环境或后台脚本。"); }
            catch (Exception error) { if (!exiting) SetStatus("服务启动失败：" + error.Message); }
            finally
            {
                scanTimer.Stop();
                serviceInput = null;
                if (process != null) { KillOwned(process); process.Dispose(); }
                if (ServiceProcess == process) ServiceProcess = null;
                activeSecrets = Array.Empty<string>();
                stopping = false;
                tray.Text = "iScreen · 未启动";
                UpdateTrayControls();
                NativeMethods.TrimMemory();
            }
        }

        private string FindIconDataUrl(string appName)
        {
            if (string.IsNullOrWhiteSpace(appName)) return "";
            foreach (var p in appIconProfiles.Values)
            {
                if (string.Equals(p.AppName, appName, StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(p.Key, appName, StringComparison.OrdinalIgnoreCase))
                    return p.IconDataUrl;
            }
            return "";
        }

        private AppIconProfile FindAppProfile(string appName)
        {
            if (string.IsNullOrWhiteSpace(appName)) return null;
            foreach (var p in appIconProfiles.Values)
            {
                if (string.Equals(p.AppName, appName, StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(p.Key, appName, StringComparison.OrdinalIgnoreCase))
                    return p;
            }
            return null;
        }

        private async Task WatchService(Process process)
        {
            string line;
            bool reportedError = false;
            while ((line = await ReadLineLimited(process.StandardOutput)) != null)
            {
                try
                {
                    using (JsonDocument doc = JsonDocument.Parse(line))
                    {
                        JsonElement data = doc.RootElement;
                        string state = GetStr(data, "state").ToLowerInvariant();
                        string message = GetStr(data, "message");

                        if (state == "paired")
                        {
                            paired = true;
                            PairingValue = "";
                            UpdateTrayControls();
                        }
                        if (data.TryGetProperty("mic", out JsonElement micEl) && micEl.ValueKind == JsonValueKind.Object)
                        {
                            string workerEp = GetStr(micEl, "endpoint");
                            if (!string.IsNullOrEmpty(workerEp)) micEndpointName = workerEp;
                            micCapturing = GetBool(micEl, "capturing", micCapturing);
                        }
                        if (state == "mode-switched")
                        {
                            string eff = GetStr(data, "effective_mode");
                            if (!string.IsNullOrEmpty(eff)) effectiveMode = eff;
                            deviceBadge = message;
                            SetStatus(message);
                            continue;
                        }
                        if (state == "mic-status")
                        {
                            BroadcastUiState();
                            continue;
                        }
                        if (state == "ready")
                        {
                            deviceBadge = message;
                            string port = GetStr(data, "port");
                            if (!string.IsNullOrEmpty(port) && !usbPorts.Contains(port))
                            {
                                usbPorts.Clear();
                                usbPorts.Add(port);
                            }
                        }
                        if (state == "scan-record" && data.TryGetProperty("record", out JsonElement recEl) && recEl.ValueKind == JsonValueKind.Object)
                        {
                            string rApp = GetStr(recEl, "app");
                            string rTitle = GetStr(recEl, "title");
                            bool rMatch = GetBool(recEl, "matched", false);
                            string rReason = GetStr(recEl, "reason");
                            recentRecords.Insert(0, new ActivityRecord
                            {
                                app = rApp,
                                title = rTitle,
                                matched = rMatch,
                                reason = rReason,
                                iconDataUrl = FindIconDataUrl(rApp)
                            });
                            if (recentRecords.Count > 24) recentRecords.RemoveAt(recentRecords.Count - 1);

                            string tag = rMatch ? "★ " : "· ";
                            recentHitSummaries.Insert(0, $"{tag}{rApp}: {rReason}");
                            if (recentHitSummaries.Count > 12) recentHitSummaries.RemoveAt(recentHitSummaries.Count - 1);
                            BroadcastUiState();
                            continue;
                        }
                        if (state == "card-pushed")
                        {
                            string pushedApp = GetStr(data, "app");
                            var prof = FindAppProfile(pushedApp);
                            if (prof != null)
                            {
                                latestPushedAppMask = prof.MaskB64;
                                latestPushedAppColor = prof.AccentHex;
                            }
                        }
                        if (state == "card-ack")
                        {
                            continue;
                        }
                        if (state == "recognizing" || state == "thinking" || state == "speaking" || state == "reply")
                        {
                            voiceMetricsText = message;
                        }
                        if (state == "error") reportedError = true;
                        if (!stopping && !exiting)
                            SetStatus(message.Length == 0 ? state : message);
                    }
                }
                catch
                {
                    SetStatus("收到未识别的后台消息。");
                }
            }
            if (!exiting && !reportedError)
                SetStatus(stopping ? "服务已停止。" : "后台服务已退出。");
        }

        private async Task StopService()
        {
            Process process = ServiceProcess;
            if (process == null || stopping) return;
            stopping = true;
            UpdateTrayControls();
            SetStatus("正在停止服务…");
            try
            {
                if (!process.HasExited && serviceInput != null)
                {
                    await serviceInput.WriteLineAsync("stop");
                    await serviceInput.FlushAsync();
                    for (int i = 0; i < 80; i++)
                    {
                        if (ServiceProcess != process || process.HasExited) break;
                        await Task.Delay(100);
                    }
                    if (ServiceProcess == process) KillOwned(process);
                }
            }
            catch (InvalidOperationException) { }
            catch (IOException) { KillOwned(process); }
        }

        private static void KillOwned(Process process)
        {
            try { if (!process.HasExited) process.Kill(true); }
            catch { }
        }

        private async Task ExitApp()
        {
            if (exiting) return;
            exiting = true;
            micPollTimer.Stop();
            UpdateTrayControls();
            CloseFlyout();
            SystemEvents.UserPreferenceChanged -= OnUserPreferenceChanged;
            SystemEvents.SessionSwitch -= OnSessionSwitch;
            if (powerNotifyHandle != IntPtr.Zero)
            {
                NativeMethods.UnregisterPowerSettingNotification(powerNotifyHandle);
                powerNotifyHandle = IntPtr.Zero;
            }
            if (discovery != null) KillOwned(discovery);
            await StopService();
            ApiKeyValue = "";
            PairingValue = "";
            tray.Visible = false;
            tray.Dispose();
            allowClose = true;
            if (IsHandleCreated) Close();
        }

        private static string GetStr(JsonElement el, string key)
        {
            if (el.ValueKind == JsonValueKind.Object && el.TryGetProperty(key, out JsonElement val))
            {
                if (val.ValueKind == JsonValueKind.String) return val.GetString() ?? "";
                if (val.ValueKind != JsonValueKind.Null && val.ValueKind != JsonValueKind.Undefined) return val.ToString();
            }
            return "";
        }

        private static bool GetBool(JsonElement el, string key, bool fallback)
        {
            if (el.ValueKind == JsonValueKind.Object && el.TryGetProperty(key, out JsonElement val))
            {
                if (val.ValueKind == JsonValueKind.True) return true;
                if (val.ValueKind == JsonValueKind.False) return false;
                if (val.ValueKind == JsonValueKind.String && bool.TryParse(val.GetString(), out bool b)) return b;
            }
            return fallback;
        }
    }
}
