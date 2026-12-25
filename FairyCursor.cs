// FairyCursor - the Triforce Project fairy (triforceproject.com) as a Windows cursor companion.
// A small winged light that flies a step behind the pointer on a spring, circles it when it rests,
// and sheds sparks as it flies. Drawn per-pixel in a click-through layered window that hovers over
// the desktop. No dependencies beyond .NET Framework (compiles with the stock csc.exe).
//
// Build:  csc.exe /nologo /target:winexe /optimize+ /platform:x64 /out:FairyCursor.exe /r:System.Drawing.dll /r:System.Windows.Forms.dll FairyCursor.cs

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;
using System.Windows.Automation;
using Microsoft.Win32;

namespace FairyCursor
{
    static class Program
    {
        [DllImport("user32.dll")] static extern bool SetProcessDPIAware();
        [DllImport("user32.dll")] static extern bool SetProcessDpiAwarenessContext(IntPtr value);
        [DllImport("user32.dll")] static extern int GetDeviceCaps(IntPtr hdc, int index);
        [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr hwnd);
        [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr hwnd, IntPtr hdc);

        [STAThread]
        static void Main(string[] args)
        {
            bool createdNew;
            using (Mutex mutex = new Mutex(true, "BottswickFairyCursor", out createdNew))
            {
                if (!createdNew) return;
                try { SetProcessDpiAwarenessContext(new IntPtr(-4)); }
                catch { try { SetProcessDPIAware(); } catch { } }
                float scale = 1f;
                try
                {
                    IntPtr dc = GetDC(IntPtr.Zero);
                    int dpi = GetDeviceCaps(dc, 88); // LOGPIXELSX
                    ReleaseDC(IntPtr.Zero, dc);
                    if (dpi > 0) scale = dpi / 96f;
                }
                catch { }
                try
                {
                    using (RegistryKey k = Registry.CurrentUser.OpenSubKey(@"Software\Bottswick\FairyCursor", false))
                    {
                        if (k != null)
                        {
                            object v = k.GetValue("Scale");
                            float saved;
                            if (v != null && float.TryParse(Convert.ToString(v, System.Globalization.CultureInfo.InvariantCulture),
                                    System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out saved)
                                && saved >= 0.4f && saved <= 3f)
                                scale = saved;
                        }
                    }
                }
                catch { }
                for (int i = 0; i < args.Length; i++)
                {
                    if (args[i].StartsWith("--scale=", StringComparison.Ordinal))
                    {
                        float f;
                        if (float.TryParse(args[i].Substring(8), System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out f) && f > 0.2f && f < 6f)
                            scale = f;
                    }
                }
                Application.EnableVisualStyles();
                Application.SetCompatibleTextRenderingDefault(false);
                Application.Run(new TrayContext(scale));
            }
        }
    }

    class Spark
    {
        public float x, y, dx, dy, size;
        public double born, life;
        public Color color;
    }

    class Palette
    {
        public Color color;
        public Bitmap glow, aura1, aura2, core;
    }

    class Overlay : Form
    {
        [StructLayout(LayoutKind.Sequential)] struct POINT { public int x, y; }
        [StructLayout(LayoutKind.Sequential)] struct SIZE { public int cx, cy; }
        [StructLayout(LayoutKind.Sequential, Pack = 1)]
        struct BLENDFUNCTION { public byte BlendOp, BlendFlags, SourceConstantAlpha, AlphaFormat; }
        [StructLayout(LayoutKind.Sequential)]
        struct BITMAPINFOHEADER
        {
            public uint biSize;
            public int biWidth;
            public int biHeight;
            public ushort biPlanes;
            public ushort biBitCount;
            public uint biCompression;
            public uint biSizeImage;
            public int biXPelsPerMeter;
            public int biYPelsPerMeter;
            public uint biClrUsed;
            public uint biClrImportant;
        }
        [StructLayout(LayoutKind.Sequential)]
        struct BITMAPINFO
        {
            public BITMAPINFOHEADER bmiHeader;
            public uint bmiColor;
        }
        [StructLayout(LayoutKind.Sequential)]
        struct CURSORINFO
        {
            public int cbSize;
            public int flags;
            public IntPtr hCursor;
            public POINT ptScreenPos;
        }

        [DllImport("user32.dll", SetLastError = true)]
        static extern bool UpdateLayeredWindow(IntPtr hwnd, IntPtr hdcDst, ref POINT pptDst, ref SIZE psize, IntPtr hdcSrc, ref POINT pptSrc, int crKey, ref BLENDFUNCTION pblend, int dwFlags);
        [DllImport("user32.dll")]
        static extern bool GetCursorPos(out POINT pt);
        [DllImport("user32.dll")]
        static extern short GetAsyncKeyState(int vKey);
        [DllImport("gdi32.dll")]
        static extern IntPtr CreateCompatibleDC(IntPtr hdc);
        [DllImport("gdi32.dll")]
        static extern IntPtr CreateDIBSection(IntPtr hdc, ref BITMAPINFO pbmi, uint usage, out IntPtr ppvBits, IntPtr hSection, uint offset);
        [DllImport("gdi32.dll")]
        static extern IntPtr SelectObject(IntPtr hdc, IntPtr hObject);
        [DllImport("gdi32.dll")]
        static extern bool DeleteObject(IntPtr hObject);
        [DllImport("gdi32.dll")]
        static extern bool DeleteDC(IntPtr hdc);
        [DllImport("user32.dll")]
        static extern IntPtr GetDC(IntPtr hwnd);
        [DllImport("user32.dll")]
        static extern int ReleaseDC(IntPtr hwnd, IntPtr hdc);
        [DllImport("user32.dll")]
        static extern bool GetCursorInfo(ref CURSORINFO pci);
        [DllImport("user32.dll")]
        static extern IntPtr LoadCursor(IntPtr hInstance, IntPtr lpCursorName);
        [DllImport("user32.dll")]
        static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int X, int Y, int cx, int cy, uint uFlags);

        static readonly Color BLUE = Color.FromArgb(150, 215, 255);
        static readonly Color GOLD = Color.FromArgb(255, 212, 120);
        const float UNIT_MARGIN = 130f;

        float scale;
        int W, H;
        Bitmap canvas;
        Graphics gfx;
        IntPtr memDc, dib, dibBits;
        IntPtr oldDib;
        byte[] copyBuf;
        readonly Random rnd = new Random();
        readonly Stopwatch clock = Stopwatch.StartNew();
        readonly List<Spark> sparks = new List<Spark>();
        readonly GraphicsPath upperWing, lowerWing;
        Palette bluePal, goldPal;
        readonly IntPtr handCursor;

        volatile bool hotShape;
        volatile bool hotUia;
        volatile bool hotStop;
        Thread hotThread;
        float hotMix;
        bool pointerMode;
        int topTick;
        double tPrev;
        float px, py, x, y, vx, vy;
        double movedAt;
        bool cursorReady;
        bool mouseDown;
        double sparkAt = -100000;

        public Overlay(float scale)
        {
            this.scale = scale;
            FormBorderStyle = FormBorderStyle.None;
            ShowInTaskbar = false;
            TopMost = true;
            StartPosition = FormStartPosition.Manual;
            Location = new Point(-32000, -32000);
            BackColor = Color.Black;
            Text = "Fairy Cursor";

            upperWing = BuildWing(true);
            lowerWing = BuildWing(false);
            handCursor = LoadCursor(IntPtr.Zero, new IntPtr(32649)); // IDC_HAND
            hotThread = new Thread(HotWorker);
            hotThread.IsBackground = true;
            hotThread.Start();

            CreateSurface();
        }

        void CreateSurface()
        {
            W = (int)Math.Ceiling(2f * UNIT_MARGIN * scale);
            H = W;
            Size = new Size(W, H);
            canvas = new Bitmap(W, H, PixelFormat.Format32bppPArgb);
            gfx = Graphics.FromImage(canvas);
            gfx.SmoothingMode = SmoothingMode.AntiAlias;
            gfx.InterpolationMode = InterpolationMode.HighQualityBilinear;
            gfx.PixelOffsetMode = PixelOffsetMode.HighQuality;
            gfx.CompositingQuality = CompositingQuality.HighQuality;
            bluePal = BuildPalette(BLUE);
            goldPal = BuildPalette(GOLD);

            BITMAPINFO bmi = new BITMAPINFO();
            bmi.bmiHeader.biSize = (uint)Marshal.SizeOf(typeof(BITMAPINFOHEADER));
            bmi.bmiHeader.biWidth = W;
            bmi.bmiHeader.biHeight = -H; // top-down
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = 0; // BI_RGB
            IntPtr screenDc = GetDC(IntPtr.Zero);
            memDc = CreateCompatibleDC(screenDc);
            dib = CreateDIBSection(screenDc, ref bmi, 0, out dibBits, IntPtr.Zero, 0);
            oldDib = SelectObject(memDc, dib);
            ReleaseDC(IntPtr.Zero, screenDc);
            copyBuf = new byte[W * H * 4];
        }

        void DestroySurface()
        {
            try
            {
                if (memDc != IntPtr.Zero) SelectObject(memDc, oldDib);
                if (dib != IntPtr.Zero) DeleteObject(dib);
                if (memDc != IntPtr.Zero) DeleteDC(memDc);
            }
            catch { }
            memDc = IntPtr.Zero; dib = IntPtr.Zero; dibBits = IntPtr.Zero;
            if (gfx != null) { gfx.Dispose(); gfx = null; }
            if (canvas != null) { canvas.Dispose(); canvas = null; }
            if (bluePal != null) { DisposePalette(bluePal); bluePal = null; }
            if (goldPal != null) { DisposePalette(goldPal); goldPal = null; }
        }

        static void DisposePalette(Palette p)
        {
            if (p.glow != null) p.glow.Dispose();
            if (p.aura1 != null) p.aura1.Dispose();
            if (p.aura2 != null) p.aura2.Dispose();
            if (p.core != null) p.core.Dispose();
        }

        public void SetScale(float s)
        {
            if (s < 0.4f) s = 0.4f;
            if (s > 3f) s = 3f;
            if (Math.Abs(s - scale) < 0.001f) return;
            DestroySurface();
            scale = s;
            CreateSurface();
        }

        public float ScaleValue { get { return scale; } }

        protected override CreateParams CreateParams
        {
            get
            {
                CreateParams cp = base.CreateParams;
                cp.ExStyle |= 0x00080000; // WS_EX_LAYERED
                cp.ExStyle |= 0x00000020; // WS_EX_TRANSPARENT (click-through)
                cp.ExStyle |= 0x00000080; // WS_EX_TOOLWINDOW (no alt-tab)
                cp.ExStyle |= 0x08000000; // WS_EX_NOACTIVATE
                return cp;
            }
        }

        protected override bool ShowWithoutActivation { get { return true; } }

        // ---------- sprite construction ----------

        static Bitmap BuildSprite(int size, Func<float, float, Color> fn)
        {
            Bitmap bmp = new Bitmap(size, size, PixelFormat.Format32bppPArgb);
            BitmapData data = bmp.LockBits(new Rectangle(0, 0, size, size), ImageLockMode.WriteOnly, PixelFormat.Format32bppPArgb);
            try
            {
                int stride = data.Stride;
                byte[] buffer = new byte[stride * size];
                float c = size / 2f;
                for (int yy = 0; yy < size; yy++)
                {
                    for (int xx = 0; xx < size; xx++)
                    {
                        float dx = xx + 0.5f - c;
                        float dy = yy + 0.5f - c;
                        Color col = fn(dx, dy);
                        float af = col.A / 255f;
                        int idx = yy * stride + xx * 4;
                        buffer[idx + 0] = (byte)Math.Round(col.B * af);
                        buffer[idx + 1] = (byte)Math.Round(col.G * af);
                        buffer[idx + 2] = (byte)Math.Round(col.R * af);
                        buffer[idx + 3] = (byte)col.A;
                    }
                }
                Marshal.Copy(buffer, 0, data.Scan0, buffer.Length);
            }
            finally { bmp.UnlockBits(data); }
            return bmp;
        }

        Palette BuildPalette(Color c)
        {
            Palette p = new Palette();
            p.color = c;
            p.glow = MakeGlow(c);
            p.aura1 = MakeAura(c, 9.5f, 9f, 0.95f);
            p.aura2 = MakeAura(c, 15.5f, 24f, 0.50f);
            p.core = MakeCore(c);
            return p;
        }

        // CSS: radial-gradient(circle, rgba(c,.44), rgba(c,.13) 42%, transparent 70%) on a 104x104 box
        Bitmap MakeGlow(Color c)
        {
            int size = Math.Max(8, (int)Math.Round(104f * scale));
            float half = size / 2f;
            float reach = half * 1.41421356f;
            return BuildSprite(size, delegate(float dx, float dy)
            {
                float r = (float)Math.Sqrt(dx * dx + dy * dy);
                float f = r / reach;
                float a;
                if (f < 0.42f) a = 0.44f + (0.13f - 0.44f) * (f / 0.42f);
                else if (f < 0.70f) a = 0.13f * (1f - (f - 0.42f) / 0.28f);
                else a = 0f;
                if (a < 0f) a = 0f;
                return Color.FromArgb((int)Math.Round(a * 255f), c.R, c.G, c.B);
            });
        }

        // CSS box-shadow: 0 0 <blur> <spread> rgba(c, strength): solid disc radius R, soft edge of width blur.
        Bitmap MakeAura(Color c, float solidRadius, float blur, float strength)
        {
            float lo = solidRadius - blur * 0.5f;
            float hi = solidRadius + blur * 0.5f;
            int size = Math.Max(4, (int)Math.Ceiling(hi * 2f * scale));
            return BuildSprite(size, delegate(float dx, float dy)
            {
                float r = (float)Math.Sqrt(dx * dx + dy * dy) / scale;
                float u = (hi - r) / (hi - lo);
                if (u <= 0f) return Color.FromArgb(0, c.R, c.G, c.B);
                if (u > 1f) u = 1f;
                float t = u * u * (3f - 2f * u);
                float a = strength * t;
                return Color.FromArgb((int)Math.Round(a * 255f), c.R, c.G, c.B);
            });
        }

        // CSS: radial-gradient(circle, #fff 0 42%, rgb(c) 78%) on a 13x13 circle
        Bitmap MakeCore(Color c)
        {
            int size = Math.Max(4, (int)Math.Round(13f * scale));
            float half = size / 2f;
            float reach = half * 1.41421356f;
            return BuildSprite(size, delegate(float dx, float dy)
            {
                float r = (float)Math.Sqrt(dx * dx + dy * dy);
                float cover = half - r + 0.5f;
                if (cover <= 0f) return Color.FromArgb(0, 255, 255, 255);
                if (cover > 1f) cover = 1f;
                float f = r / reach;
                int cr, cg, cb;
                if (f <= 0.42f) { cr = 255; cg = 255; cb = 255; }
                else if (f < 0.78f)
                {
                    float q = (f - 0.42f) / 0.36f;
                    cr = (int)Math.Round(255f + (c.R - 255f) * q);
                    cg = (int)Math.Round(255f + (c.G - 255f) * q);
                    cb = (int)Math.Round(255f + (c.B - 255f) * q);
                }
                else { cr = c.R; cg = c.G; cb = c.B; }
                return Color.FromArgb((int)Math.Round(cover * 255f), cr, cg, cb);
            });
        }

        static GraphicsPath BuildWing(bool upper)
        {
            GraphicsPath p = new GraphicsPath();
            if (upper)
            {
                p.AddBezier(2, -1, 8, -14, 22, -27, 36, -28);
                p.AddBezier(36, -28, 37, -17, 24, -5, 2, -1);
            }
            else
            {
                p.AddBezier(2, 1, 9, 3, 20, 11, 25, 21);
                p.AddBezier(25, 21, 15, 19, 6, 10, 2, 1);
            }
            p.CloseFigure();
            return p;
        }

        // ---------- simulation ----------

        // Runs on a worker thread: is the pointer over something pressable?
        // Two signals: the OS hand cursor (webs, Electron apps) and UI Automation hit-testing
        // (native buttons, links, tabs, list items, checkboxes...) for the rest of the desktop.
        void HotWorker()
        {
            int lastX = int.MinValue, lastY = int.MinValue;
            Stopwatch sw = Stopwatch.StartNew();
            long lastCheck = -10000;
            while (!hotStop)
            {
                try
                {
                    POINT pt;
                    bool moved = false;
                    if (GetCursorPos(out pt) && (pt.x != lastX || pt.y != lastY))
                    {
                        moved = true;
                        lastX = pt.x;
                        lastY = pt.y;
                    }
                    if (moved || sw.ElapsedMilliseconds - lastCheck > 600)
                    {
                        lastCheck = sw.ElapsedMilliseconds;
                        bool hot = false;
                        AutomationElement el = AutomationElement.FromPoint(new System.Windows.Point(lastX, lastY));
                        for (int depth = 0; el != null && depth < 4; depth++)
                        {
                            if (IsPressable(el)) { hot = true; break; }
                            try { el = TreeWalker.ControlViewWalker.GetParent(el); }
                            catch { break; }
                        }
                        hotUia = hot;
                    }
                }
                catch { hotUia = false; }
                Thread.Sleep(110);
            }
        }

        static bool IsPressable(AutomationElement el)
        {
            // Concrete interactive control types only. Generic containers (panes, groups,
            // scrollbars) can also expose InvokePattern and would make whole windows hot.
            try
            {
                ControlType ct = el.Current.ControlType;
                return ct == ControlType.Button || ct == ControlType.Hyperlink || ct == ControlType.MenuItem ||
                       ct == ControlType.CheckBox || ct == ControlType.RadioButton || ct == ControlType.TabItem ||
                       ct == ControlType.ComboBox || ct == ControlType.SplitButton || ct == ControlType.ListItem ||
                       ct == ControlType.TreeItem || ct == ControlType.Slider || ct == ControlType.Spinner;
            }
            catch { return false; }
        }

        static float Tri(double u)
        {
            double f = u - Math.Floor(u);
            if (((long)Math.Floor(u)) % 2 != 0) f = 1.0 - f;
            return (float)f;
        }
        static float EaseInOut(float p) { return p * p * (3f - 2f * p); }

        void SpawnSpark(double t, float sx, float sy, bool burst, Color color)
        {
            if (sparks.Count >= 40) return;
            Spark sp = new Spark();
            sp.color = color;
            sp.x = sx; sp.y = sy;
            sp.size = (2f + (float)rnd.NextDouble() * 3f) * scale;
            double angle = rnd.NextDouble() * Math.PI * 2.0;
            float r = (burst ? 18f + (float)rnd.NextDouble() * 28f : 3f + (float)rnd.NextDouble() * 8f) * scale;
            sp.dx = (float)Math.Cos(angle) * r;
            sp.dy = (float)(Math.Sin(angle) * r + (burst ? 0f : (14f + rnd.NextDouble() * 18f) * scale));
            sp.life = (0.55 + rnd.NextDouble() * 0.6) * 1000.0;
            sp.born = t;
            sparks.Add(sp);
        }

        public void Step()
        {
            double t = clock.Elapsed.TotalMilliseconds;
            float dt = 0.016f;
            if (tPrev > 0) dt = (float)((t - tPrev) / 1000.0);
            if (dt > 0.034f) dt = 0.034f;
            if (dt <= 0f) dt = 0.001f;
            tPrev = t;

            POINT cur;
            if (!GetCursorPos(out cur)) return;
            float nx = cur.x, ny = cur.y;
            if (!cursorReady)
            {
                cursorReady = true;
                px = nx; py = ny;
                x = px - 90f * scale;
                y = py - 70f * scale;
                movedAt = t;
            }
            if (nx != px || ny != py) movedAt = t;
            px = nx; py = ny;

            // over something pressable: hand cursor shape, or UI Automation says it can be pressed.
            // If the app hides the OS pointer (fullscreen games like GTA6), the fairy rides on the
            // cursor itself so the pointer stays visible.
            CURSORINFO ci = new CURSORINFO();
            ci.cbSize = Marshal.SizeOf(typeof(CURSORINFO));
            bool cursorShown = false;
            if (GetCursorInfo(ref ci))
            {
                cursorShown = (ci.flags & 0x0001) != 0 && ci.hCursor != IntPtr.Zero;
                hotShape = cursorShown && ci.hCursor == handCursor;
            }
            else hotShape = false;
            pointerMode = !cursorShown;
            bool hotNow = hotShape || hotUia;
            float hmTarget = hotNow ? 1f : 0f;
            float hmStep = dt / 0.28f; // the site's .28s cross-fade
            if (hotMix < hmTarget) hotMix = Math.Min(hmTarget, hotMix + hmStep);
            else if (hotMix > hmTarget) hotMix = Math.Max(hmTarget, hotMix - hmStep);
            Color sparkColor = hotNow ? GOLD : BLUE;

            if (pointerMode)
            {
                // glued to the pointer; the fairy is the visible cursor
                x = px; y = py; vx = 0f; vy = 0f;
            }
            else
            {
                // Rests: circle the pointer. In flight: at its shoulder. (Dynamics from triforceproject.com)
                double a = t * 0.0021;
                float gx, gy;
                if (t - movedAt > 900.0)
                {
                    gx = px + (float)Math.Cos(a) * 36f * scale;
                    gy = py - 6f * scale + (float)Math.Sin(a) * 22f * scale;
                }
                else
                {
                    gx = px + (26f + (float)Math.Cos(a * 1.3) * 5f) * scale;
                    gy = py + (-28f + (float)Math.Sin(a * 2.1) * 6f) * scale;
                }
                vx += ((gx - x) * 120f - vx * 15f) * dt;
                vy += ((gy - y) * 120f - vy * 15f) * dt;
                x += vx * dt;
                y += vy * dt;

                float speed = (float)Math.Sqrt(vx * vx + vy * vy);
                if (speed > 150f * scale && t - sparkAt > 42.0)
                {
                    sparkAt = t;
                    SpawnSpark(t,
                        x + ((float)rnd.NextDouble() - 0.5f) * 8f * scale,
                        y + ((float)rnd.NextDouble() - 0.5f) * 8f * scale,
                        false, sparkColor);
                }
            }

            bool down = (GetAsyncKeyState(0x01) & 0x8000) != 0 || (GetAsyncKeyState(0x02) & 0x8000) != 0;
            if (down && !mouseDown)
            {
                for (int i = 0; i < 9; i++) SpawnSpark(t, x, y, true, sparkColor);
            }
            mouseDown = down;

            for (int i = sparks.Count - 1; i >= 0; i--)
            {
                if (t - sparks[i].born >= sparks[i].life) sparks.RemoveAt(i);
            }

            Render(t);

            // stay above a fullscreen game that also claims topmost
            if (++topTick >= 45)
            {
                topTick = 0;
                SetWindowPos(Handle, new IntPtr(-1), 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010);
            }
        }

        // ---------- rendering ----------

        void DrawSprite(Bitmap bmp, float cx, float cy, float w, float h, float opacity)
        {
            float left = cx - w / 2f, top = cy - h / 2f;
            if (opacity >= 0.999f)
            {
                gfx.DrawImage(bmp, new RectangleF(left, top, w, h));
                return;
            }
            ColorMatrix cm = new ColorMatrix();
            cm.Matrix33 = opacity;
            ImageAttributes attrs = new ImageAttributes();
            attrs.SetColorMatrix(cm, ColorMatrixFlag.Default, ColorAdjustType.Bitmap);
            try
            {
                PointF[] pts = new PointF[]
                {
                    new PointF(left, top),
                    new PointF(left + w, top),
                    new PointF(left, top + h)
                };
                gfx.DrawImage(bmp, pts, new RectangleF(0, 0, bmp.Width, bmp.Height), GraphicsUnit.Pixel, attrs);
            }
            finally { attrs.Dispose(); }
        }

        void DrawWing(GraphicsPath path, float sx, float rotDeg, bool flip, Color c, float opacity)
        {
            double rad = rotDeg * Math.PI / 180.0;
            float cos = (float)Math.Cos(rad), sin = (float)Math.Sin(rad);
            float a = sx * cos, b = sx * sin, cc = -sin, d = cos;
            if (flip) { a = -a; cc = -cc; }
            GraphicsState st = gfx.Save();
            gfx.MultiplyTransform(new Matrix(a, b, cc, d, 0, 0), MatrixOrder.Prepend);

            // drop-shadow(0 0 4px rgba(c,.85)) approximated with soft strokes underneath the fill
            int[] widths = new int[] { 12, 7, 4 };
            int[] alphas = new int[] { 22, 46, 92 };
            for (int i = 0; i < widths.Length; i++)
            {
                using (Pen pen = new Pen(Color.FromArgb((int)(alphas[i] * opacity), c.R, c.G, c.B), widths[i]))
                {
                    pen.LineJoin = LineJoin.Round;
                    gfx.DrawPath(pen, path);
                }
            }

            // linearGradient x1=0 y1=0 x2=36 y2=0: #fff .95 -> rgb(c) .6 -> rgb(c) .1
            using (LinearGradientBrush lgb = new LinearGradientBrush(new PointF(0, 0), new PointF(36, 0), Color.White, c))
            {
                ColorBlend cb = new ColorBlend(3);
                cb.Positions = new float[] { 0f, 0.5f, 1f };
                cb.Colors = new Color[]
                {
                    Color.FromArgb((int)(242 * opacity), 255, 255, 255),
                    Color.FromArgb((int)(153 * opacity), c.R, c.G, c.B),
                    Color.FromArgb((int)(26 * opacity), c.R, c.G, c.B)
                };
                lgb.InterpolationColors = cb;
                gfx.FillPath(lgb, path);
            }
            gfx.Restore(st);
        }

        void DrawFairy(double t, float cx, float cy)
        {
            float tilt = (vx / scale) * 0.035f;
            if (tilt < -24f) tilt = -24f;
            if (tilt > 24f) tilt = 24f;

            // world transform: scale -> rotate(tilt) -> translate(cx,cy)
            Matrix world = new Matrix();
            world.Translate(cx, cy);
            world.Rotate(tilt);
            world.Scale(scale, scale);
            gfx.Transform = world;

            // two bodies cross-faded like the site: blue on its own, gold over what can be pressed
            if (hotMix < 0.999f) DrawFairyBody(t, bluePal, 1f - hotMix);
            if (hotMix > 0.001f) DrawFairyBody(t, goldPal, hotMix);
        }

        void DrawFairyBody(double t, Palette pal, float alpha)
        {
            Color c = pal.color;

            // the glow breathes: scale 1 -> 1.15, opacity 1 -> .76, 2.2s
            float breathe = EaseInOut(Tri(t / 2200.0));
            float glowScale = 1f + 0.15f * breathe;
            float glowOpacity = (1f - 0.24f * breathe) * alpha;
            DrawSprite(pal.glow, 0f, 0f, 104f * glowScale, 104f * glowScale, glowOpacity);

            // wings flap: scaleX 1 -> .36, rotate 0 -> -7deg, .14s alternate, lower wing delayed -.07s
            float pUp = EaseInOut(Tri(t / 140.0));
            float pLo = EaseInOut(Tri((t + 70.0) / 140.0));
            float sxUp = 1f - 0.64f * pUp, rotUp = -7f * pUp;
            float sxLo = 1f - 0.64f * pLo, rotLo = -7f * pLo;
            DrawWing(upperWing, sxUp, rotUp, false, c, alpha);
            DrawWing(lowerWing, sxLo, rotLo, false, c, alpha);
            DrawWing(upperWing, sxUp, rotUp, true, c, alpha);
            DrawWing(lowerWing, sxLo, rotLo, true, c, alpha);

            // glint: 50x1.5 line, scaleX .5 -> 1, opacity .3 -> .9, 2.2s
            float gp = EaseInOut(Tri(t / 2200.0));
            float gscale = 0.5f + 0.5f * gp;
            float gop = (0.3f + 0.6f * gp) * alpha;
            using (LinearGradientBrush gb = new LinearGradientBrush(new PointF(-25f * gscale, 0f), new PointF(25f * gscale, 0f), Color.Transparent, Color.Transparent))
            {
                ColorBlend gcb = new ColorBlend(3);
                gcb.Positions = new float[] { 0f, 0.5f, 1f };
                gcb.Colors = new Color[]
                {
                    Color.FromArgb(0, 255, 255, 255),
                    Color.FromArgb((int)(229f * gop), 255, 255, 255),
                    Color.FromArgb(0, 255, 255, 255)
                };
                gb.InterpolationColors = gcb;
                gfx.FillRectangle(gb, -25f * gscale, -0.75f, 50f * gscale, 1.5f);
            }

            // core with box-shadow: 0 0 24px 9px rgba(c,.5), 0 0 9px 3px rgba(c,.95); 13px radial white -> c
            DrawSprite(pal.aura2, 0f, 0f, 55f, 55f, alpha);
            DrawSprite(pal.aura1, 0f, 0f, 28f, 28f, alpha);
            DrawSprite(pal.core, 0f, 0f, 13f, 13f, alpha);
        }

        void DrawSparks(double t, int left, int top)
        {
            gfx.ResetTransform();
            for (int i = 0; i < sparks.Count; i++)
            {
                Spark sp = sparks[i];
                Color c = sp.color;
                float p = (float)((t - sp.born) / sp.life);
                if (p < 0f) p = 0f;
                if (p > 1f) p = 1f;
                float e = 1f - (float)Math.Pow(1f - p, 2.2);
                float sx = sp.x - left + sp.dx * e;
                float sy = sp.y - top + sp.dy * e;
                float size = sp.size * (1f - 0.85f * e);
                float fade = 1f - e;
                float baseR = size / 2f;

                using (SolidBrush b = new SolidBrush(Color.FromArgb((int)(0.10f * 255f * fade), c.R, c.G, c.B)))
                {
                    float r = baseR + 9f * scale;
                    gfx.FillEllipse(b, sx - r, sy - r, r * 2f, r * 2f);
                }
                using (SolidBrush b = new SolidBrush(Color.FromArgb((int)(0.22f * 255f * fade), c.R, c.G, c.B)))
                {
                    float r = baseR + 4f * scale;
                    gfx.FillEllipse(b, sx - r, sy - r, r * 2f, r * 2f);
                }
                using (SolidBrush b = new SolidBrush(Color.FromArgb((int)(0.50f * 255f * fade), c.R, c.G, c.B)))
                {
                    float r = baseR + 1.5f * scale;
                    gfx.FillEllipse(b, sx - r, sy - r, r * 2f, r * 2f);
                }
                using (SolidBrush b = new SolidBrush(Color.FromArgb((int)(0.95f * 255f * fade), c.R, c.G, c.B)))
                {
                    gfx.FillEllipse(b, sx - baseR, sy - baseR, baseR * 2f, baseR * 2f);
                }
            }
        }

        void Render(double t)
        {
            DrawFrame(t);
            Present();
        }

        void DrawFrame(double t)
        {
            int left = (int)Math.Round(x - W / 2f);
            int top = (int)Math.Round(y - H / 2f);
            float cx = x - left, cy = y - top;

            gfx.ResetTransform();
            gfx.Clear(Color.Transparent);
            DrawSparks(t, left, top);
            DrawFairy(t, cx, cy);
            gfx.ResetTransform();
        }

        void Present()
        {
            int left = (int)Math.Round(x - W / 2f);
            int top = (int)Math.Round(y - H / 2f);
            POINT dst; dst.x = left; dst.y = top;
            SIZE sz; sz.cx = W; sz.cy = H;
            POINT src; src.x = 0; src.y = 0;
            BLENDFUNCTION blend = new BLENDFUNCTION();
            blend.BlendOp = 0;
            blend.BlendFlags = 0;
            blend.SourceConstantAlpha = 255;
            blend.AlphaFormat = 1;

            // copy the GDI+ canvas into the DIB section the layered window reads from
            BitmapData bd = canvas.LockBits(new Rectangle(0, 0, W, H), ImageLockMode.ReadOnly, PixelFormat.Format32bppPArgb);
            try
            {
                int stride = bd.Stride;
                if (stride == W * 4)
                {
                    Marshal.Copy(bd.Scan0, copyBuf, 0, copyBuf.Length);
                }
                else
                {
                    for (int yy = 0; yy < H; yy++)
                        Marshal.Copy(new IntPtr(bd.Scan0.ToInt64() + (long)yy * stride), copyBuf, yy * W * 4, W * 4);
                }
            }
            finally { canvas.UnlockBits(bd); }
            Marshal.Copy(copyBuf, 0, dibBits, copyBuf.Length);

            UpdateLayeredWindow(Handle, IntPtr.Zero, ref dst, ref sz, memDc, ref src, 0, ref blend, 2);
        }

        protected override void Dispose(bool disposing)
        {
            hotStop = true;
            if (disposing)
            {
                DestroySurface();
            }
            base.Dispose(disposing);
        }
    }

    class TrayContext : ApplicationContext
    {
        const string RUNKEY = @"Software\Microsoft\Windows\CurrentVersion\Run";
        const string RUNVAL = "FairyCursor";
        readonly Overlay overlay;
        readonly NotifyIcon tray;
        readonly System.Windows.Forms.Timer timer;
        readonly ToolStripMenuItem startupItem;

        static Icon MakeIcon()
        {
            using (Bitmap bmp = new Bitmap(32, 32, PixelFormat.Format32bppPArgb))
            using (Graphics ig = Graphics.FromImage(bmp))
            {
                ig.SmoothingMode = SmoothingMode.AntiAlias;
                ig.Clear(Color.Transparent);
                for (int i = 4; i >= 1; i--)
                {
                    float r = 7f + i * 2.6f;
                    using (SolidBrush b = new SolidBrush(Color.FromArgb(20 + (4 - i) * 26, 150, 215, 255)))
                        ig.FillEllipse(b, 16f - r, 16f - r, r * 2f, r * 2f);
                }
                using (SolidBrush b = new SolidBrush(Color.FromArgb(255, 150, 215, 255)))
                    ig.FillEllipse(b, 16f - 4.5f, 16f - 4.5f, 9f, 9f);
                using (SolidBrush b = new SolidBrush(Color.White))
                    ig.FillEllipse(b, 16f - 2.4f, 16f - 2.4f, 4.8f, 4.8f);
                IntPtr h = bmp.GetHicon();
                return Icon.FromHandle(h);
            }
        }

        static bool IsStartupEnabled()
        {
            try
            {
                using (RegistryKey k = Registry.CurrentUser.OpenSubKey(RUNKEY, false))
                {
                    if (k == null) return false;
                    return k.GetValue(RUNVAL) != null;
                }
            }
            catch { return false; }
        }

        static void SetStartup(bool on)
        {
            try
            {
                using (RegistryKey k = Registry.CurrentUser.OpenSubKey(RUNKEY, true))
                {
                    if (k == null) return;
                    if (on) k.SetValue(RUNVAL, "\"" + Application.ExecutablePath + "\"");
                    else k.DeleteValue(RUNVAL, false);
                }
            }
            catch { }
        }

        static void SaveScale(float s)
        {
            try
            {
                using (RegistryKey k = Registry.CurrentUser.CreateSubKey(@"Software\Bottswick\FairyCursor"))
                {
                    if (k != null) k.SetValue("Scale", s.ToString(System.Globalization.CultureInfo.InvariantCulture));
                }
            }
            catch { }
        }

        public TrayContext(float scale)
        {
            overlay = new Overlay(scale);
            overlay.Show();

            tray = new NotifyIcon();
            tray.Icon = MakeIcon();
            tray.Text = "Fairy Cursor - the Triforce fairy follows your mouse";
            ContextMenuStrip menu = new ContextMenuStrip();
            ToolStripMenuItem title = new ToolStripMenuItem("Fairy Cursor");
            title.Enabled = false;
            menu.Items.Add(title);
            startupItem = new ToolStripMenuItem("Start with Windows");
            startupItem.Checked = IsStartupEnabled();
            startupItem.Click += delegate
            {
                bool next = !startupItem.Checked;
                SetStartup(next);
                startupItem.Checked = IsStartupEnabled();
            };
            menu.Items.Add(startupItem);

            ToolStripMenuItem sizeItem = new ToolStripMenuItem("Size");
            float[] sizes = new float[] { 0.75f, 1f, 1.25f, 1.5f, 2f };
            string[] labels = new string[] { "Small (75%)", "Normal (100%)", "Large (125%)", "Larger (150%)", "Huge (200%)" };
            ToolStripMenuItem[] sizeItems = new ToolStripMenuItem[sizes.Length];
            for (int i = 0; i < sizes.Length; i++)
            {
                int idx = i;
                ToolStripMenuItem it = new ToolStripMenuItem(labels[i]);
                it.Checked = Math.Abs(overlay.ScaleValue - sizes[i]) < 0.01f;
                it.Click += delegate
                {
                    overlay.SetScale(sizes[idx]);
                    for (int j = 0; j < sizeItems.Length; j++) sizeItems[j].Checked = (j == idx);
                    SaveScale(sizes[idx]);
                };
                sizeItems[i] = it;
                sizeItem.DropDownItems.Add(it);
            }
            menu.Items.Add(sizeItem);

            menu.Items.Add(new ToolStripSeparator());
            ToolStripMenuItem quit = new ToolStripMenuItem("Quit");
            quit.Click += delegate { Quit(); };
            menu.Items.Add(quit);
            tray.ContextMenuStrip = menu;
            tray.MouseClick += delegate(object s, MouseEventArgs e)
            {
                if (e.Button == MouseButtons.Left) menu.Show(Control.MousePosition);
            };
            tray.Visible = true;
            tray.ShowBalloonTip(6000, "Fairy Cursor", "The fairy is following your mouse. Right-click the tray icon to quit.", ToolTipIcon.Info);

            timer = new System.Windows.Forms.Timer();
            timer.Interval = 15;
            timer.Tick += delegate
            {
                try { overlay.Step(); }
                catch { }
            };
            timer.Start();
        }

        void Quit()
        {
            timer.Stop();
            tray.Visible = false;
            overlay.Close();
            overlay.Dispose();
            tray.Dispose();
            ExitThread();
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                if (timer != null) timer.Dispose();
                if (tray != null) tray.Dispose();
                if (overlay != null) overlay.Dispose();
            }
            base.Dispose(disposing);
        }
    }
}
