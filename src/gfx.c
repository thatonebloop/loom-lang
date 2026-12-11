/* Canvas, colors, 2D primitives, bitmap font, PNG export, terminal backend and the game loop. */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__unix__) || defined(__APPLE__)
#include <signal.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#define HAVE_TERM 1
#endif

#include "gfx.h"

Canvas G;

/* ======================================================================
 * helpers
 * ====================================================================== */
double gfx_num(Value *a, int i, const char *fn) {
    if (a[i].t != V_NUM) loom_error(0, "%s() argument %d must be a number, got %s", fn, i + 1, type_name(a[i]));
    return a[i].as.n;
}

uint32_t gfx_color(Value *a, int i, const char *fn) {
    if (a[i].t != V_NUM) loom_error(0, "%s() argument %d must be a color (number like 0xFF8800 or rgb(...)), got %s", fn, i + 1, type_name(a[i]));
    double d = a[i].as.n;
    return (uint32_t)(d < 0 ? 0 : d > 16777215 ? 16777215 : d);
}

static ObjString *gfx_str(Value *a, int i, const char *fn) {
    if (!IS_OBJ(a[i], O_STR)) loom_error(0, "%s() argument %d must be a string, got %s", fn, i + 1, type_name(a[i]));
    return (ObjString *)a[i].as.o;
}

void need_canvas(void) {
    if (!G.px) loom_error(0, "no canvas yet: call game(width, height) first");
}

static int ci(double v) {            /* clamp a coordinate into a safe int range */
    if (v < -100000) return -100000;
    if (v > 100000) return 100000;
    return (int)floor(v);
}

void gfx_define(const char *name, Value v) { env_define(vm.globals, intern(name, (int)strlen(name)), v); }

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/* ======================================================================
 * colors: packed 0xRRGGBB numbers
 * ====================================================================== */
static uint32_t pack(double r, double g, double b) {
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return ((uint32_t)(r + 0.5) << 16) | ((uint32_t)(g + 0.5) << 8) | (uint32_t)(b + 0.5);
}

uint32_t gfx_shade(uint32_t c, double f) {
    return pack(((c >> 16) & 255) * f, ((c >> 8) & 255) * f, (c & 255) * f);
}

uint32_t gfx_mix(uint32_t a, uint32_t b, double t) {
    double ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    double br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    return pack(ar + (br - ar) * t, ag + (bg - ag) * t, ab + (bb - ab) * t);
}

static Value n_rgb(int argc, Value *a) { (void)argc; return NUM_V(pack(gfx_num(a, 0, "rgb"), gfx_num(a, 1, "rgb"), gfx_num(a, 2, "rgb"))); }
static Value n_rgbf(int argc, Value *a) { (void)argc; return NUM_V(pack(gfx_num(a, 0, "rgbf") * 255, gfx_num(a, 1, "rgbf") * 255, gfx_num(a, 2, "rgbf") * 255)); }
static Value n_hsv(int argc, Value *a) {
    (void)argc;
    double h = gfx_num(a, 0, "hsv"), s = gfx_num(a, 1, "hsv"), v = gfx_num(a, 2, "hsv");
    h = h - floor(h);
    double r, g, b, f = h * 6 - floor(h * 6);
    double p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
    switch ((int)floor(h * 6) % 6) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
    return NUM_V(pack(r * 255, g * 255, b * 255));
}
static Value n_red(int argc, Value *a) { (void)argc; return NUM_V((gfx_color(a, 0, "red") >> 16) & 255); }
static Value n_green(int argc, Value *a) { (void)argc; return NUM_V((gfx_color(a, 0, "green") >> 8) & 255); }
static Value n_blue(int argc, Value *a) { (void)argc; return NUM_V(gfx_color(a, 0, "blue") & 255); }
static Value n_mix(int argc, Value *a) { (void)argc; return NUM_V(gfx_mix(gfx_color(a, 0, "mix"), gfx_color(a, 1, "mix"), gfx_num(a, 2, "mix"))); }
static Value n_shade(int argc, Value *a) { (void)argc; return NUM_V(gfx_shade(gfx_color(a, 0, "shade"), gfx_num(a, 1, "shade"))); }

/* ======================================================================
 * 2D primitives (integer maths, so results are identical on every platform)
 * ====================================================================== */
void gfx_plot(int x, int y, uint32_t c) {
    if ((unsigned)x < (unsigned)G.w && (unsigned)y < (unsigned)G.h) G.px[y * G.w + x] = c;
}

static void hline(int x0, int x1, int y, uint32_t c) {
    if (y < 0 || y >= G.h) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x0 < 0) x0 = 0;
    if (x1 >= G.w) x1 = G.w - 1;
    for (int x = x0; x <= x1; x++) G.px[y * G.w + x] = c;
}

void gfx_line(int x0, int y0, int x1, int y1, uint32_t c) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        gfx_plot(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void fill_rect(int x, int y, int w, int h, uint32_t c) {
    for (int j = y; j < y + h; j++) hline(x, x + w - 1, j, c);
}

static void fill_circle(int cx, int cy, int r, uint32_t c) {
    for (int dy = -r; dy <= r; dy++) {
        int dx = (int)floor(sqrt((double)(r * r - dy * dy)) + 0.5);
        hline(cx - dx, cx + dx, cy + dy, c);
    }
}

static void circle(int cx, int cy, int r, uint32_t c) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        gfx_plot(cx + x, cy + y, c); gfx_plot(cx - x, cy + y, c); gfx_plot(cx + x, cy - y, c); gfx_plot(cx - x, cy - y, c);
        gfx_plot(cx + y, cy + x, c); gfx_plot(cx - y, cy + x, c); gfx_plot(cx + y, cy - x, c); gfx_plot(cx - y, cy - x, c);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

static long edge(int ax, int ay, int bx, int by, int px, int py) {
    return (long)(bx - ax) * (py - ay) - (long)(by - ay) * (px - ax);
}

static void fill_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t c) {
    long area = edge(x0, y0, x1, y1, x2, y2);
    if (area == 0) return;
    int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
    int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= G.w) maxx = G.w - 1;
    if (maxy >= G.h) maxy = G.h - 1;
    for (int y = miny; y <= maxy; y++)
        for (int x = minx; x <= maxx; x++) {
            long w0 = edge(x1, y1, x2, y2, x, y), w1 = edge(x2, y2, x0, y0, x, y), w2 = edge(x0, y0, x1, y1, x, y);
            if (area > 0 ? (w0 >= 0 && w1 >= 0 && w2 >= 0) : (w0 <= 0 && w1 <= 0 && w2 <= 0)) G.px[y * G.w + x] = c;
        }
}

/* classic 5x7 font, ASCII 32..126, one byte per column (bit 0 = top row) */
static const uint8_t FONT[95][5] = {
    {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
    {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},
    {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x14,0x08,0x3E,0x08,0x14},{0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},{0x00,0x56,0x36,0x00,0x00},
    {0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},
    {0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},
    {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},
    {0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40},
    {0x00,0x01,0x02,0x04,0x00},{0x20,0x54,0x54,0x54,0x78},{0x7F,0x48,0x44,0x44,0x38},{0x38,0x44,0x44,0x44,0x20},
    {0x38,0x44,0x44,0x48,0x7F},{0x38,0x54,0x54,0x54,0x18},{0x08,0x7E,0x09,0x01,0x02},{0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78},{0x00,0x44,0x7D,0x40,0x00},{0x20,0x40,0x44,0x3D,0x00},{0x7F,0x10,0x28,0x44,0x00},
    {0x00,0x41,0x7F,0x40,0x00},{0x7C,0x04,0x18,0x04,0x78},{0x7C,0x08,0x04,0x04,0x78},{0x38,0x44,0x44,0x44,0x38},
    {0x7C,0x14,0x14,0x14,0x08},{0x08,0x14,0x14,0x18,0x7C},{0x7C,0x08,0x04,0x04,0x08},{0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20},{0x3C,0x40,0x40,0x20,0x7C},{0x1C,0x20,0x40,0x20,0x1C},{0x3C,0x40,0x30,0x40,0x3C},
    {0x44,0x28,0x10,0x28,0x44},{0x0C,0x50,0x50,0x50,0x3C},{0x44,0x64,0x54,0x4C,0x44},{0x00,0x08,0x36,0x41,0x00},
    {0x00,0x00,0x7F,0x00,0x00},{0x00,0x41,0x36,0x08,0x00},{0x10,0x08,0x08,0x10,0x08},
};

static int draw_text(const char *s, int len, int x, int y, uint32_t c, int scale) {
    int pen = x;
    for (int i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch >= 32 && ch <= 126)
            for (int col = 0; col < 5; col++)
                for (int row = 0; row < 7; row++)
                    if (FONT[ch - 32][col] & (1 << row)) fill_rect(pen + col * scale, y + row * scale, scale, scale, c);
        pen += 6 * scale;
    }
    return pen - x;
}

/* ======================================================================
 * PNG export (uncompressed deflate blocks: no zlib dependency)
 * ====================================================================== */
static uint32_t crc_table[256];
static void crc_init(void) {
    if (crc_table[1]) return;
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}
static uint32_t crc_update(uint32_t crc, const uint8_t *p, size_t n) {
    crc = ~crc;
    while (n--) crc = crc_table[(crc ^ *p++) & 255] ^ (crc >> 8);
    return ~crc;
}
static void put32(FILE *f, uint32_t v) { fputc(v >> 24, f); fputc(v >> 16, f); fputc(v >> 8, f); fputc(v, f); }
static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len) {
    put32(f, len);
    fwrite(type, 1, 4, f);
    if (len) fwrite(data, 1, len, f);
    uint32_t crc = crc_update(0, (const uint8_t *)type, 4);
    if (len) crc = crc_update(crc, data, len);
    put32(f, crc);
}

static bool write_png(const char *path) {
    if (!G.px) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    crc_init();
    size_t stride = (size_t)G.w * 3 + 1, raw_len = stride * (size_t)G.h;
    uint8_t *raw = malloc(raw_len);
    for (int y = 0; y < G.h; y++) {
        uint8_t *row = raw + (size_t)y * stride;
        *row++ = 0;
        for (int x = 0; x < G.w; x++) {
            uint32_t c = G.px[y * G.w + x];
            *row++ = (uint8_t)(c >> 16); *row++ = (uint8_t)(c >> 8); *row++ = (uint8_t)c;
        }
    }
    size_t nblocks = (raw_len + 65534) / 65535, z_len = 2 + raw_len + nblocks * 5 + 4;
    uint8_t *z = malloc(z_len), *q = z;
    *q++ = 0x78; *q++ = 0x01;
    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < raw_len; i++) { s1 = (s1 + raw[i]) % 65521; s2 = (s2 + s1) % 65521; }
    for (size_t off = 0; off < raw_len; off += 65535) {
        size_t n = raw_len - off < 65535 ? raw_len - off : 65535;
        *q++ = (off + n >= raw_len) ? 1 : 0;
        *q++ = (uint8_t)n; *q++ = (uint8_t)(n >> 8); *q++ = (uint8_t)~n; *q++ = (uint8_t)(~n >> 8);
        memcpy(q, raw + off, n);
        q += n;
    }
    uint32_t adler = (s2 << 16) | s1;
    *q++ = (uint8_t)(adler >> 24); *q++ = (uint8_t)(adler >> 16); *q++ = (uint8_t)(adler >> 8); *q++ = (uint8_t)adler;
    uint8_t ihdr[13] = {(uint8_t)(G.w >> 24), (uint8_t)(G.w >> 16), (uint8_t)(G.w >> 8), (uint8_t)G.w,
                        (uint8_t)(G.h >> 24), (uint8_t)(G.h >> 16), (uint8_t)(G.h >> 8), (uint8_t)G.h, 8, 2, 0, 0, 0};
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    fwrite(sig, 1, 8, f);
    chunk(f, "IHDR", ihdr, 13);
    chunk(f, "IDAT", z, (uint32_t)(q - z));
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(raw);
    free(z);
    return true;
}

/* ======================================================================
 * window / input / frame loop
 * ====================================================================== */
static struct {
    bool headless_forced, headless, active, quit, term_on;
    long max_frames, calls;
    int fps;
    double dt, last_t, sim_time, start_t;
    char png_path[512];
    bool want_png;
    uint8_t evt[256];
    double last_evt[256];
    uint32_t *prev;
} S = {.fps = 30, .dt = 1.0 / 30};

void gfx_configure(bool headless, long frames, const char *png_path) {
    S.headless_forced = headless;
    S.max_frames = frames;
    if (png_path) { snprintf(S.png_path, sizeof S.png_path, "%s", png_path); S.want_png = true; }
}

#ifdef HAVE_TERM
static struct termios orig_tio;
static bool raw_on;

static void write_all(const char *p, size_t n) {
    while (n) {
        ssize_t w = write(1, p, n);
        if (w <= 0) return;
        p += w;
        n -= (size_t)w;
    }
}
static void term_leave(void) {
    if (!raw_on) return;
    tcsetattr(0, TCSANOW, &orig_tio);
    const char *s = "\x1b[0m\x1b[?25h\x1b[?1049l";
    write_all(s, strlen(s));
    raw_on = false;
}
static void on_signal(int sig) { term_leave(); _exit(128 + sig); }
static void term_enter(const char *title) {
    tcgetattr(0, &orig_tio);
    struct termios t = orig_tio;
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    tcsetattr(0, TCSANOW, &t);
    raw_on = true;
    write_all("\x1b[?1049h\x1b[?25l\x1b[2J", 19);
    if (title && *title) { char tmp[300]; int n = snprintf(tmp, sizeof tmp, "\x1b]0;%s\x07", title); write_all(tmp, (size_t)n); }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
}

static void present_term(void) {
    Buf out = {0};
    char tmp[64];
    int rows = (G.h + 1) / 2;
    for (int row = 0; row < rows; row++) {
        int y0 = row * 2, y1 = y0 + 1;
        bool dirty = !S.prev;
        for (int x = 0; x < G.w && !dirty; x++) {
            uint32_t top = G.px[y0 * G.w + x], bot = y1 < G.h ? G.px[y1 * G.w + x] : 0;
            if (S.prev[y0 * G.w + x] != top || (y1 < G.h && S.prev[y1 * G.w + x] != bot)) dirty = true;
        }
        if (!dirty) continue;
        int n = snprintf(tmp, sizeof tmp, "\x1b[%d;1H", row + 1);
        buf_add(&out, tmp, n);
        int64_t lf = -1, lb = -1;
        for (int x = 0; x < G.w; x++) {
            uint32_t top = G.px[y0 * G.w + x], bot = y1 < G.h ? G.px[y1 * G.w + x] : 0;
            if (top != lf) { n = snprintf(tmp, sizeof tmp, "\x1b[38;2;%u;%u;%um", (top >> 16) & 255, (top >> 8) & 255, top & 255); buf_add(&out, tmp, n); lf = top; }
            if (bot != lb) { n = snprintf(tmp, sizeof tmp, "\x1b[48;2;%u;%u;%um", (bot >> 16) & 255, (bot >> 8) & 255, bot & 255); buf_add(&out, tmp, n); lb = bot; }
            buf_add(&out, "\xe2\x96\x80", 3);                    /* upper half block */
        }
    }
    if (out.len) write_all(out.d, (size_t)out.len);
    buf_free(&out);
    if (!S.prev) S.prev = malloc((size_t)G.w * (size_t)G.h * sizeof(uint32_t));
    memcpy(S.prev, G.px, (size_t)G.w * (size_t)G.h * sizeof(uint32_t));
}

enum { K_LEFT = 1, K_RIGHT, K_UP, K_DOWN };

static void poll_input(void) {
    memset(S.evt, 0, sizeof S.evt);
    unsigned char buf[256];
    ssize_t n = read(0, buf, sizeof buf);
    double t = now_s();
    for (ssize_t i = 0; i < n; i++) {
        int code = buf[i];
        if (code == 3) { S.quit = true; continue; }
        if (code == 27) {
            if (i + 2 < n && buf[i + 1] == '[') {
                char d = (char)buf[i + 2];
                code = d == 'A' ? K_UP : d == 'B' ? K_DOWN : d == 'C' ? K_RIGHT : d == 'D' ? K_LEFT : 0;
                i += 2;
            } else {
                S.quit = true;                              /* lone ESC leaves the game */
                continue;
            }
        } else if (code == '\n') code = '\r';
        else if (code >= 'A' && code <= 'Z') code += 32;
        if (code > 0) { S.evt[code] = 1; S.last_evt[code] = t; }
    }
}
#else
static void term_leave(void) {}
#endif

void gfx_shutdown(void) {
    term_leave();
    if (S.want_png && G.px) {
        if (!write_png(S.png_path)) fprintf(stderr, "loom: could not write '%s'\n", S.png_path);
        S.want_png = false;
    }
}

static Value n_game(int argc, Value *a) {
    int w = (int)gfx_num(a, 0, "game"), h = (int)gfx_num(a, 1, "game");
    if (w < 1 || h < 1 || w > 4096 || h > 4096) loom_error(0, "game() size must be between 1 and 4096");
    const char *title = argc > 2 && IS_OBJ(a[2], O_STR) ? ((ObjString *)a[2].as.o)->chars : "Loom";
    free(G.px); free(G.depth); free(S.prev);
    S.prev = NULL;
    G.w = w; G.h = h;
    G.px = calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    G.depth = malloc((size_t)w * (size_t)h * sizeof(float));
    for (long i = 0; i < (long)w * h; i++) G.depth[i] = 1e30f;
    S.headless = S.headless_forced;
#ifdef HAVE_TERM
    if (!S.headless && (!isatty(0) || !isatty(1))) S.headless = true;
    if (!S.headless && !S.term_on) {
        struct winsize ws;
        if (ioctl(1, TIOCGWINSZ, &ws) == 0 && (ws.ws_col < w || ws.ws_row < (h + 1) / 2 + 1))
            loom_error(0, "terminal too small: game(%d, %d) needs %d x %d characters but this terminal is %d x %d "
                          "(enlarge the window, shrink the game, or run with --headless)",
                       w, h, w, (h + 1) / 2 + 1, ws.ws_col, ws.ws_row);
        term_enter(title);
        S.term_on = true;
        atexit(gfx_shutdown);
        loom_seed((uint64_t)time(NULL));
    }
#else
    S.headless = true;
#endif
    if (S.headless && S.max_frames == 0) S.max_frames = 120;     /* never loop forever without a display */
    S.active = true;
    S.quit = false;
    S.calls = 0;
    S.start_t = S.last_t = now_s();
    S.dt = 1.0 / S.fps;
    return NIL_V;
}

static Value n_frame(int argc, Value *a) {
    (void)argc; (void)a;
    need_canvas();
    S.calls++;
#ifdef HAVE_TERM
    if (S.term_on) {
        present_term();
        poll_input();
        double want = S.last_t + 1.0 / S.fps, t = now_s();
        if (t < want) {
            struct timespec ts = {0, (long)((want - t) * 1e9)};
            nanosleep(&ts, NULL);
        }
        t = now_s();
        S.dt = t - S.last_t > 0.1 ? 0.1 : t - S.last_t;
        S.last_t = t;
    } else
#endif
    {
        S.dt = 1.0 / S.fps;                         /* headless: simulated, fully deterministic clock */
        S.sim_time = (double)S.calls * S.dt;
    }
    if (S.max_frames && S.calls > S.max_frames) S.quit = true;
    return BOOL_V(!S.quit);
}

static int key_code(Value *a, const char *fn) {
    ObjString *s = gfx_str(a, 0, fn);
    if (!strcmp(s->chars, "left")) return K_LEFT;
    if (!strcmp(s->chars, "right")) return K_RIGHT;
    if (!strcmp(s->chars, "up")) return K_UP;
    if (!strcmp(s->chars, "down")) return K_DOWN;
    if (!strcmp(s->chars, "space")) return ' ';
    if (!strcmp(s->chars, "enter")) return '\r';
    if (!strcmp(s->chars, "esc")) return 27;
    if (s->len == 1) { char c = s->chars[0]; return (c >= 'A' && c <= 'Z') ? c + 32 : (unsigned char)c; }
    loom_error(0, "%s(): unknown key \"%s\" (use left/right/up/down/space/enter or a single character)", fn, s->chars);
}
static Value n_key(int argc, Value *a) { (void)argc; return BOOL_V(S.evt[key_code(a, "key")] != 0); }
static Value n_key_held(int argc, Value *a) {
    (void)argc;
    int c = key_code(a, "key_held");
    return BOOL_V(S.evt[c] || (S.last_evt[c] > 0 && now_s() - S.last_evt[c] < 0.15));
}

static Value n_quit(int argc, Value *a) { (void)argc; (void)a; S.quit = true; return NIL_V; }
static Value n_fps(int argc, Value *a) { (void)argc; double f = gfx_num(a, 0, "fps"); S.fps = f < 1 ? 1 : f > 240 ? 240 : (int)f; return NIL_V; }
static Value n_delta(int argc, Value *a) { (void)argc; (void)a; return NUM_V(S.dt); }
static Value n_time(int argc, Value *a) { (void)argc; (void)a; return NUM_V(S.active && S.headless ? S.sim_time : now_s() - S.start_t); }
static Value n_sleep(int argc, Value *a) {
    (void)argc;
    double ms = gfx_num(a, 0, "sleep");
    if (ms > 0) { struct timespec ts = {(time_t)(ms / 1000), (long)(fmod(ms, 1000) * 1e6)}; nanosleep(&ts, NULL); }
    return NIL_V;
}
static Value n_width(int argc, Value *a) { (void)argc; (void)a; need_canvas(); return NUM_V(G.w); }
static Value n_height(int argc, Value *a) { (void)argc; (void)a; need_canvas(); return NUM_V(G.h); }
static Value n_is_headless(int argc, Value *a) { (void)argc; (void)a; return BOOL_V(S.headless); }

/* ======================================================================
 * drawing natives
 * ====================================================================== */
static Value n_clear(int argc, Value *a) {
    need_canvas();
    uint32_t c = argc ? gfx_color(a, 0, "clear") : 0;
    for (long i = 0; i < (long)G.w * G.h; i++) { G.px[i] = c; G.depth[i] = 1e30f; }
    g3d_frame_reset();
    return NIL_V;
}
static Value n_pixel(int argc, Value *a) { (void)argc; need_canvas(); gfx_plot(ci(gfx_num(a, 0, "pixel")), ci(gfx_num(a, 1, "pixel")), gfx_color(a, 2, "pixel")); return NIL_V; }
static Value n_get_pixel(int argc, Value *a) {
    (void)argc;
    need_canvas();
    int x = ci(gfx_num(a, 0, "get_pixel")), y = ci(gfx_num(a, 1, "get_pixel"));
    if ((unsigned)x >= (unsigned)G.w || (unsigned)y >= (unsigned)G.h) return NIL_V;
    return NUM_V(G.px[y * G.w + x]);
}
static Value n_line(int argc, Value *a) {
    (void)argc; need_canvas();
    gfx_line(ci(gfx_num(a, 0, "line")), ci(gfx_num(a, 1, "line")), ci(gfx_num(a, 2, "line")), ci(gfx_num(a, 3, "line")), gfx_color(a, 4, "line"));
    return NIL_V;
}
static Value n_fill_rect(int argc, Value *a) {
    (void)argc; need_canvas();
    fill_rect(ci(gfx_num(a, 0, "fill_rect")), ci(gfx_num(a, 1, "fill_rect")), ci(gfx_num(a, 2, "fill_rect")), ci(gfx_num(a, 3, "fill_rect")), gfx_color(a, 4, "fill_rect"));
    return NIL_V;
}
static Value n_rect(int argc, Value *a) {
    (void)argc; need_canvas();
    int x = ci(gfx_num(a, 0, "rect")), y = ci(gfx_num(a, 1, "rect")), w = ci(gfx_num(a, 2, "rect")), h = ci(gfx_num(a, 3, "rect"));
    uint32_t c = gfx_color(a, 4, "rect");
    if (w < 1 || h < 1) return NIL_V;
    hline(x, x + w - 1, y, c);
    hline(x, x + w - 1, y + h - 1, c);
    for (int j = y; j < y + h; j++) { gfx_plot(x, j, c); gfx_plot(x + w - 1, j, c); }
    return NIL_V;
}
static Value n_circle(int argc, Value *a) {
    (void)argc; need_canvas();
    int r = ci(gfx_num(a, 2, "circle"));
    if (r >= 0) circle(ci(gfx_num(a, 0, "circle")), ci(gfx_num(a, 1, "circle")), r, gfx_color(a, 3, "circle"));
    return NIL_V;
}
static Value n_fill_circle(int argc, Value *a) {
    (void)argc; need_canvas();
    int r = ci(gfx_num(a, 2, "fill_circle"));
    if (r >= 0 && r < 20000) fill_circle(ci(gfx_num(a, 0, "fill_circle")), ci(gfx_num(a, 1, "fill_circle")), r, gfx_color(a, 3, "fill_circle"));
    return NIL_V;
}
static Value n_fill_triangle(int argc, Value *a) {
    (void)argc; need_canvas();
    fill_triangle(ci(gfx_num(a, 0, "fill_triangle")), ci(gfx_num(a, 1, "fill_triangle")), ci(gfx_num(a, 2, "fill_triangle")),
                  ci(gfx_num(a, 3, "fill_triangle")), ci(gfx_num(a, 4, "fill_triangle")), ci(gfx_num(a, 5, "fill_triangle")), gfx_color(a, 6, "fill_triangle"));
    return NIL_V;
}
static Value n_text(int argc, Value *a) {
    need_canvas();
    Buf b = {0};
    show_value(&b, a[0], false, 0);
    int scale = argc > 4 ? ci(gfx_num(a, 4, "text")) : 1;
    if (scale < 1) scale = 1;
    if (scale > 32) scale = 32;
    uint32_t c = argc > 3 ? gfx_color(a, 3, "text") : 0xFFFFFF;
    if (b.len) draw_text(b.d, b.len, ci(gfx_num(a, 1, "text")), ci(gfx_num(a, 2, "text")), c, scale);
    buf_free(&b);
    return NIL_V;
}
static Value n_text_width(int argc, Value *a) {
    Buf b = {0};
    show_value(&b, a[0], false, 0);
    int scale = argc > 1 ? ci(gfx_num(a, 1, "text_width")) : 1;
    int w = b.len * 6 * (scale < 1 ? 1 : scale) - (b.len ? scale : 0);
    buf_free(&b);
    return NUM_V(w);
}

/* fullscreen fragment shader written in Loom: shader_fill(fn(x, y, u, v, t) { return color; }) */
static Value n_shader_fill(int argc, Value *a) {
    (void)argc;
    need_canvas();
    if (!IS_OBJ(a[0], O_CLOSURE) && !IS_OBJ(a[0], O_NATIVE)) loom_error(0, "shader_fill() needs a function, got %s", type_name(a[0]));
    Value args[5];
    args[4] = NUM_V(S.active && S.headless ? S.sim_time : now_s() - S.start_t);
    for (int y = 0; y < G.h; y++)
        for (int x = 0; x < G.w; x++) {
            args[0] = NUM_V(x); args[1] = NUM_V(y);
            args[2] = NUM_V((x + 0.5) / G.w); args[3] = NUM_V((y + 0.5) / G.h);
            Value r = vm_call(a[0], 5, args);
            if (r.t == V_NUM) G.px[y * G.w + x] = (uint32_t)(r.as.n < 0 ? 0 : r.as.n > 16777215 ? 16777215 : r.as.n);
            else if (r.t != V_NIL) loom_error(0, "shader must return a color number (or nil to skip), got %s", type_name(r));
        }
    return NIL_V;
}

static Value n_save_png(int argc, Value *a) {
    (void)argc;
    need_canvas();
    return BOOL_V(write_png(gfx_str(a, 0, "save_png")->chars));
}
static Value n_frame_hash(int argc, Value *a) {
    (void)argc; (void)a;
    need_canvas();
    uint32_t h = 2166136261u;
    for (long i = 0; i < (long)G.w * G.h; i++) { h ^= G.px[i]; h *= 16777619u; }
    return NUM_V(h);
}

static const struct { const char *name; int min, max; NativeFn fn; } GFX_BUILTINS[] = {
    {"game", 2, 3, n_game}, {"frame", 0, 0, n_frame}, {"quit", 0, 0, n_quit}, {"fps", 1, 1, n_fps},
    {"delta", 0, 0, n_delta}, {"time", 0, 0, n_time}, {"sleep", 1, 1, n_sleep},
    {"width", 0, 0, n_width}, {"height", 0, 0, n_height}, {"headless", 0, 0, n_is_headless},
    {"key", 1, 1, n_key}, {"key_held", 1, 1, n_key_held},
    {"rgb", 3, 3, n_rgb}, {"rgbf", 3, 3, n_rgbf}, {"hsv", 3, 3, n_hsv}, {"red", 1, 1, n_red}, {"green", 1, 1, n_green},
    {"blue", 1, 1, n_blue}, {"mix", 3, 3, n_mix}, {"shade", 2, 2, n_shade},
    {"clear", 0, 1, n_clear}, {"pixel", 3, 3, n_pixel}, {"get_pixel", 2, 2, n_get_pixel}, {"line", 5, 5, n_line},
    {"rect", 5, 5, n_rect}, {"fill_rect", 5, 5, n_fill_rect}, {"circle", 4, 4, n_circle}, {"fill_circle", 4, 4, n_fill_circle},
    {"fill_triangle", 7, 7, n_fill_triangle}, {"text", 3, 5, n_text}, {"text_width", 1, 2, n_text_width},
    {"shader_fill", 1, 1, n_shader_fill}, {"save_png", 1, 1, n_save_png}, {"frame_hash", 0, 0, n_frame_hash},
};

static const struct { const char *name; uint32_t color; } PALETTE[] = {
    {"BLACK", 0x000000}, {"WHITE", 0xFFFFFF}, {"RED", 0xE63946}, {"GREEN", 0x2ECC71}, {"BLUE", 0x3A86FF},
    {"YELLOW", 0xFFD60A}, {"ORANGE", 0xFF8C1A}, {"PINK", 0xFF6FB5}, {"PURPLE", 0x9B5DE5}, {"CYAN", 0x00D4FF},
    {"GRAY", 0x808080}, {"DARK", 0x14141E}, {"SKY", 0x87CEEB}, {"BROWN", 0x8B5A2B}, {"LIME", 0xB6E63A},
};

void install_gfx_builtins(void) {
    for (size_t i = 0; i < sizeof GFX_BUILTINS / sizeof *GFX_BUILTINS; i++) {
        ObjNative *n = (ObjNative *)alloc_obj(sizeof(ObjNative), O_NATIVE, true);
        n->name = GFX_BUILTINS[i].name;
        n->min = GFX_BUILTINS[i].min;
        n->max = GFX_BUILTINS[i].max;
        n->fn = GFX_BUILTINS[i].fn;
        gfx_define(n->name, OBJ_V(n));
    }
    for (size_t i = 0; i < sizeof PALETTE / sizeof *PALETTE; i++) gfx_define(PALETTE[i].name, NUM_V(PALETTE[i].color));
}
