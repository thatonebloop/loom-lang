/* Software 3D: matrix stack, procedural meshes, near-plane clipping, a z-buffered
 * perspective-correct rasterizer with lighting/fog, and fragment shaders written in Loom. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"

#define PI_ 3.14159265358979323846

/* ---------- state ---------- */
static double M[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};   /* model matrix (column-major) */
static double MS[32][16];
static int sp;
static double V[16], Pm[16];
static double eye[3] = {0, 0, 5};
static double fov_deg = 60;
static bool cam_set;
static int proj_w, proj_h;
static double Ldir[3] = {0.3714, 0.7428, 0.5571};
static double ambient = 0.28;
static bool lighting = true, cull = true, wire = false;
static bool fog_on;
static uint32_t fog_col;
static double fog_near, fog_far = 1;

/* ---------- matrices ---------- */
static void m_ident(double *m) { memset(m, 0, 16 * sizeof(double)); m[0] = m[5] = m[10] = m[15] = 1; }
static void m_mul(const double *a, const double *b, double *o) {
    double t[16];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            double s = 0;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            t[c * 4 + r] = s;
        }
    memcpy(o, t, sizeof t);
}
static void xform(const double *m, double x, double y, double z, double *o) {
    for (int i = 0; i < 4; i++) o[i] = m[i] * x + m[4 + i] * y + m[8 + i] * z + m[12 + i];
}
static void cofactor3(const double *m, double c[3][3]) {
    double a[3][3];
    for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) a[r][k] = m[k * 4 + r];
    c[0][0] = a[1][1]*a[2][2] - a[1][2]*a[2][1]; c[0][1] = -(a[1][0]*a[2][2] - a[1][2]*a[2][0]); c[0][2] = a[1][0]*a[2][1] - a[1][1]*a[2][0];
    c[1][0] = -(a[0][1]*a[2][2] - a[0][2]*a[2][1]); c[1][1] = a[0][0]*a[2][2] - a[0][2]*a[2][0]; c[1][2] = -(a[0][0]*a[2][1] - a[0][1]*a[2][0]);
    c[2][0] = a[0][1]*a[1][2] - a[0][2]*a[1][1]; c[2][1] = -(a[0][0]*a[1][2] - a[0][2]*a[1][0]); c[2][2] = a[0][0]*a[1][1] - a[0][1]*a[1][0];
}

static void set_camera(double ex, double ey, double ez, double tx, double ty, double tz, double fov) {
    double z[3] = {ex - tx, ey - ty, ez - tz};
    double zl = sqrt(z[0]*z[0] + z[1]*z[1] + z[2]*z[2]);
    if (zl < 1e-9) { z[2] = 1; zl = 1; }
    for (int i = 0; i < 3; i++) z[i] /= zl;
    double x[3] = {z[2], 0, -z[0]};                      /* cross((0,1,0), z) */
    double xl = sqrt(x[0]*x[0] + x[2]*x[2]);
    if (xl < 1e-9) { x[0] = 1; x[2] = 0; xl = 1; }       /* looking straight up/down */
    x[0] /= xl; x[2] /= xl;
    double y[3] = {z[1]*x[2] - z[2]*x[1], z[2]*x[0] - z[0]*x[2], z[0]*x[1] - z[1]*x[0]};
    m_ident(V);
    V[0] = x[0]; V[4] = x[1]; V[8] = x[2];
    V[1] = y[0]; V[5] = y[1]; V[9] = y[2];
    V[2] = z[0]; V[6] = z[1]; V[10] = z[2];
    V[12] = -(x[0]*ex + x[1]*ey + x[2]*ez);
    V[13] = -(y[0]*ex + y[1]*ey + y[2]*ez);
    V[14] = -(z[0]*ex + z[1]*ey + z[2]*ez);
    eye[0] = ex; eye[1] = ey; eye[2] = ez;
    fov_deg = fov;
    cam_set = true;
    proj_w = 0;                                          /* force projection rebuild */
}

static void prepare_camera(void) {
    need_canvas();
    if (!cam_set) set_camera(0, 0, 5, 0, 0, 0, 60);
    if (proj_w != G.w || proj_h != G.h) {
        double f = 1.0 / tan(fov_deg * PI_ / 360.0), aspect = (double)G.w / G.h, n = 0.1, fa = 100;
        memset(Pm, 0, sizeof Pm);
        Pm[0] = f / aspect; Pm[5] = f;
        Pm[10] = (fa + n) / (n - fa); Pm[11] = -1; Pm[14] = 2 * fa * n / (n - fa);
        proj_w = G.w; proj_h = G.h;
    }
}

void g3d_frame_reset(void) { m_ident(M); sp = 0; }

/* ---------- procedural meshes ---------- */
typedef struct { double *p, *n, *u; int *ix; int nv, nt, cv, ct; } MB;

static int mb_v(MB *b, double x, double y, double z, double nx, double ny, double nz, double u, double v) {
    if (b->nv == b->cv) {
        b->cv = b->cv ? b->cv * 2 : 64;
        b->p = realloc(b->p, (size_t)b->cv * 3 * sizeof(double));
        b->n = realloc(b->n, (size_t)b->cv * 3 * sizeof(double));
        b->u = realloc(b->u, (size_t)b->cv * 2 * sizeof(double));
    }
    int i = b->nv++;
    b->p[i*3] = x; b->p[i*3+1] = y; b->p[i*3+2] = z;
    b->n[i*3] = nx; b->n[i*3+1] = ny; b->n[i*3+2] = nz;
    b->u[i*2] = u; b->u[i*2+1] = v;
    return i;
}
static void mb_t(MB *b, int x, int y, int z) {
    if (b->nt == b->ct) { b->ct = b->ct ? b->ct * 2 : 64; b->ix = realloc(b->ix, (size_t)b->ct * 3 * sizeof(int)); }
    int *t = b->ix + b->nt * 3;
    t[0] = x; t[1] = y; t[2] = z;
    b->nt++;
}
/* orient: flip triangles whose geometric normal disagrees with their vertex normals */
static ObjMesh *mb_done(MB *b, bool orient) {
    if (orient)
        for (int i = 0; i < b->nt; i++) {
            int *t = b->ix + i * 3;
            const double *p0 = b->p + t[0]*3, *p1 = b->p + t[1]*3, *p2 = b->p + t[2]*3;
            double e1[3] = {p1[0]-p0[0], p1[1]-p0[1], p1[2]-p0[2]}, e2[3] = {p2[0]-p0[0], p2[1]-p0[1], p2[2]-p0[2]};
            double f[3] = {e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0]};
            double d = 0;
            for (int k = 0; k < 3; k++) d += f[k] * (b->n[t[0]*3+k] + b->n[t[1]*3+k] + b->n[t[2]*3+k]);
            if (d < 0) { int s = t[1]; t[1] = t[2]; t[2] = s; }
        }
    ObjMesh *m = new_mesh(b->nv, b->nt);
    memcpy(m->pos, b->p, (size_t)b->nv * 3 * sizeof(double));
    memcpy(m->nrm, b->n, (size_t)b->nv * 3 * sizeof(double));
    memcpy(m->uv, b->u, (size_t)b->nv * 2 * sizeof(double));
    memcpy(m->idx, b->ix, (size_t)b->nt * 3 * sizeof(int));
    free(b->p); free(b->n); free(b->u); free(b->ix);
    return m;
}

static ObjMesh *make_cube(void) {
    static const double F[6][9] = {      /* normal, u axis, v axis (u x v = normal) */
        {1,0,0, 0,1,0, 0,0,1}, {-1,0,0, 0,0,1, 0,1,0}, {0,1,0, 0,0,1, 1,0,0},
        {0,-1,0, 1,0,0, 0,0,1}, {0,0,1, 1,0,0, 0,1,0}, {0,0,-1, 0,1,0, 1,0,0}};
    static const int S[4][2] = {{-1,-1}, {1,-1}, {1,1}, {-1,1}};
    MB b = {0};
    for (int f = 0; f < 6; f++) {
        int base = b.nv;
        for (int k = 0; k < 4; k++) {
            double s = S[k][0], t = S[k][1];
            mb_v(&b, 0.5*F[f][0] + 0.5*s*F[f][3] + 0.5*t*F[f][6], 0.5*F[f][1] + 0.5*s*F[f][4] + 0.5*t*F[f][7],
                 0.5*F[f][2] + 0.5*s*F[f][5] + 0.5*t*F[f][8], F[f][0], F[f][1], F[f][2], (s + 1) / 2, (t + 1) / 2);
        }
        mb_t(&b, base, base + 1, base + 2);
        mb_t(&b, base, base + 2, base + 3);
    }
    return mb_done(&b, false);
}

static ObjMesh *make_sphere(int n) {
    MB b = {0};
    int L = 2 * n;
    for (int i = 0; i <= n; i++) {
        double phi = PI_ * i / n;
        for (int j = 0; j <= L; j++) {
            double th = 2 * PI_ * j / L;
            double x = sin(phi) * cos(th), y = cos(phi), z = sin(phi) * sin(th);
            mb_v(&b, 0.5*x, 0.5*y, 0.5*z, x, y, z, (double)j / L, (double)i / n);
        }
    }
    for (int i = 0; i < n; i++)
        for (int j = 0; j < L; j++) {
            int a = i * (L + 1) + j, c = a + L + 1;
            mb_t(&b, a, c, a + 1);
            mb_t(&b, a + 1, c, c + 1);
        }
    return mb_done(&b, true);
}

static ObjMesh *make_plane(int n) {
    MB b = {0};
    for (int i = 0; i <= n; i++)
        for (int j = 0; j <= n; j++) mb_v(&b, (double)j / n - 0.5, 0, (double)i / n - 0.5, 0, 1, 0, (double)j / n, (double)i / n);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            int a = i * (n + 1) + j, c = a + n + 1;
            mb_t(&b, a, c, a + 1);
            mb_t(&b, a + 1, c, c + 1);
        }
    return mb_done(&b, true);
}

static ObjMesh *make_torus(int n, int m, double r) {
    MB b = {0};
    double R = 0.5 - r;
    for (int i = 0; i <= n; i++) {
        double u = 2 * PI_ * i / n;
        for (int j = 0; j <= m; j++) {
            double v = 2 * PI_ * j / m;
            double cx = cos(v) * cos(u), cy = sin(v), cz = cos(v) * sin(u);
            mb_v(&b, (R + r * cos(v)) * cos(u), r * sin(v), (R + r * cos(v)) * sin(u), cx, cy, cz, (double)i / n, (double)j / m);
        }
    }
    for (int i = 0; i < n; i++)
        for (int j = 0; j < m; j++) {
            int a = i * (m + 1) + j, c = a + m + 1;
            mb_t(&b, a, c, a + 1);
            mb_t(&b, a + 1, c, c + 1);
        }
    return mb_done(&b, true);
}

static ObjMesh *make_cone(int n) {
    MB b = {0};
    double inv = 1.0 / sqrt(1.25);
    for (int j = 0; j < n; j++) {
        double t0 = 2 * PI_ * j / n, t1 = 2 * PI_ * (j + 1) / n, tm = (t0 + t1) / 2;
        int a = mb_v(&b, 0.5*cos(t0), -0.5, 0.5*sin(t0), cos(t0)*inv, 0.5*inv, sin(t0)*inv, (double)j / n, 1);
        int c = mb_v(&b, 0.5*cos(t1), -0.5, 0.5*sin(t1), cos(t1)*inv, 0.5*inv, sin(t1)*inv, (double)(j + 1) / n, 1);
        int ap = mb_v(&b, 0, 0.5, 0, cos(tm)*inv, 0.5*inv, sin(tm)*inv, (double)(j + 0.5) / n, 0);
        mb_t(&b, a, ap, c);
    }
    int ctr = mb_v(&b, 0, -0.5, 0, 0, -1, 0, 0.5, 0.5);
    for (int j = 0; j < n; j++) {
        double t0 = 2 * PI_ * j / n, t1 = 2 * PI_ * (j + 1) / n;
        int a = mb_v(&b, 0.5*cos(t0), -0.5, 0.5*sin(t0), 0, -1, 0, 0.5+0.5*cos(t0), 0.5+0.5*sin(t0));
        int c = mb_v(&b, 0.5*cos(t1), -0.5, 0.5*sin(t1), 0, -1, 0, 0.5+0.5*cos(t1), 0.5+0.5*sin(t1));
        mb_t(&b, ctr, a, c);
    }
    return mb_done(&b, true);
}

static ObjMesh *make_cylinder(int n) {
    MB b = {0};
    for (int j = 0; j <= n; j++) {
        double t = 2 * PI_ * j / n;
        mb_v(&b, 0.5*cos(t), -0.5, 0.5*sin(t), cos(t), 0, sin(t), (double)j / n, 1);
        mb_v(&b, 0.5*cos(t), 0.5, 0.5*sin(t), cos(t), 0, sin(t), (double)j / n, 0);
    }
    for (int j = 0; j < n; j++) {
        int a = j * 2;
        mb_t(&b, a, a + 1, a + 2);
        mb_t(&b, a + 1, a + 3, a + 2);
    }
    for (int cap = 0; cap < 2; cap++) {
        double y = cap ? 0.5 : -0.5, ny = cap ? 1 : -1;
        int ctr = mb_v(&b, 0, y, 0, 0, ny, 0, 0.5, 0.5);
        for (int j = 0; j < n; j++) {
            double t0 = 2 * PI_ * j / n, t1 = 2 * PI_ * (j + 1) / n;
            int a = mb_v(&b, 0.5*cos(t0), y, 0.5*sin(t0), 0, ny, 0, 0.5+0.5*cos(t0), 0.5+0.5*sin(t0));
            int c = mb_v(&b, 0.5*cos(t1), y, 0.5*sin(t1), 0, ny, 0, 0.5+0.5*cos(t1), 0.5+0.5*sin(t1));
            mb_t(&b, ctr, a, c);
        }
    }
    return mb_done(&b, true);
}

/* ---------- rasterizer ---------- */
typedef struct { double c[4], w[3], n[3], uv[2]; } Vx;     /* clip pos, world pos, normal, uv */

static void lerp_vx(Vx *o, const Vx *a, const Vx *b, double t) {
    for (int i = 0; i < 4; i++) o->c[i] = a->c[i] + (b->c[i] - a->c[i]) * t;
    for (int i = 0; i < 3; i++) { o->w[i] = a->w[i] + (b->w[i] - a->w[i]) * t; o->n[i] = a->n[i] + (b->n[i] - a->n[i]) * t; }
    for (int i = 0; i < 2; i++) o->uv[i] = a->uv[i] + (b->uv[i] - a->uv[i]) * t;
}

static int clip_near(const Vx *in, Vx *out) {               /* keeps z + w >= 0 */
    int m = 0;
    for (int i = 0; i < 3; i++) {
        const Vx *a = &in[i], *b = &in[(i + 1) % 3];
        double da = a->c[2] + a->c[3], db = b->c[2] + b->c[3];
        if (da >= 0) out[m++] = *a;
        if ((da >= 0) != (db >= 0)) lerp_vx(&out[m++], a, b, da / (da - db));
    }
    return m;
}

static uint32_t finish(uint32_t col, double n[3], const double w[3], bool back) {
    if (lighting) {
        double len = sqrt(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
        if (len > 1e-12) {
            double s = back ? -1 / len : 1 / len;
            double nl = (n[0]*Ldir[0] + n[1]*Ldir[1] + n[2]*Ldir[2]) * s;
            if (nl < 0) nl = 0;
            col = gfx_shade(col, ambient + (1 - ambient) * nl);
        }
    }
    if (fog_on) {
        double dx = w[0] - eye[0], dy = w[1] - eye[1], dz = w[2] - eye[2];
        double t = (sqrt(dx*dx + dy*dy + dz*dz) - fog_near) / (fog_far - fog_near);
        col = gfx_mix(col, fog_col, t < 0 ? 0 : t > 1 ? 1 : t);
    }
    return col;
}

static void raster(const Vx *v0, const Vx *v1, const Vx *v2, uint32_t base, Value shader) {
    const Vx *v[3] = {v0, v1, v2};
    double sx[3], sy[3], sz[3], iw[3];
    for (int i = 0; i < 3; i++) {
        iw[i] = 1.0 / v[i]->c[3];
        sx[i] = (v[i]->c[0] * iw[i] * 0.5 + 0.5) * G.w;
        sy[i] = (0.5 - v[i]->c[1] * iw[i] * 0.5) * G.h;
        sz[i] = v[i]->c[2] * iw[i];
    }
    double area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
    if (area == 0) return;
    bool back = area > 0;                                    /* front faces are CCW in NDC = negative here */
    if (cull && back) return;
    double inv = 1.0 / area;
    int minx = (int)floor(fmin(sx[0], fmin(sx[1], sx[2]))), maxx = (int)ceil(fmax(sx[0], fmax(sx[1], sx[2])));
    int miny = (int)floor(fmin(sy[0], fmin(sy[1], sy[2]))), maxy = (int)ceil(fmax(sy[0], fmax(sy[1], sy[2])));
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx > G.w - 1) maxx = G.w - 1;
    if (maxy > G.h - 1) maxy = G.h - 1;
    bool use_shader = shader.t != V_NIL;
    for (int y = miny; y <= maxy; y++) {
        double py = y + 0.5;
        for (int x = minx; x <= maxx; x++) {
            double px = x + 0.5;
            double l0 = ((sx[2] - sx[1]) * (py - sy[1]) - (sy[2] - sy[1]) * (px - sx[1])) * inv;
            double l1 = ((sx[0] - sx[2]) * (py - sy[2]) - (sy[0] - sy[2]) * (px - sx[2])) * inv;
            double l2 = 1 - l0 - l1;
            if (l0 < -1e-9 || l1 < -1e-9 || l2 < -1e-9) continue;
            double z = l0 * sz[0] + l1 * sz[1] + l2 * sz[2];
            if (z > 1.0) continue;
            int idx = y * G.w + x;
            if ((float)z >= G.depth[idx]) continue;
            double p0 = l0 * iw[0], p1 = l1 * iw[1], p2 = l2 * iw[2], ps = p0 + p1 + p2;
            p0 /= ps; p1 /= ps; p2 /= ps;
            double n[3], w[3], uv[2];
            for (int k = 0; k < 3; k++) { n[k] = p0 * v0->n[k] + p1 * v1->n[k] + p2 * v2->n[k]; w[k] = p0 * v0->w[k] + p1 * v1->w[k] + p2 * v2->w[k]; }
            for (int k = 0; k < 2; k++) uv[k] = p0 * v0->uv[k] + p1 * v1->uv[k] + p2 * v2->uv[k];
            uint32_t col = base;
            if (use_shader) {
                double ln = sqrt(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]), s = ln > 1e-12 ? (back ? -1 / ln : 1 / ln) : 0;
                Value args[8] = {NUM_V(uv[0]), NUM_V(uv[1]), NUM_V(n[0]*s), NUM_V(n[1]*s), NUM_V(n[2]*s), NUM_V(w[0]), NUM_V(w[1]), NUM_V(w[2])};
                Value r = vm_call(shader, 8, args);
                if (r.t == V_NIL) continue;                         /* discard */
                if (r.t != V_NUM) loom_error(0, "mesh shader must return a color number (or nil to discard), got %s", type_name(r));
                col = (uint32_t)(r.as.n < 0 ? 0 : r.as.n > 16777215 ? 16777215 : r.as.n);
            }
            G.px[idx] = finish(col, n, w, back);
            G.depth[idx] = (float)z;
        }
    }
}

/* depth-tested 3D line between two clip-space points */
static void line_clip(double a[4], double b[4], uint32_t col) {
    double da = a[2] + a[3], db = b[2] + b[3];
    if (da < 0 && db < 0) return;
    double t = da / (da - db), c[4];
    if (da < 0 || db < 0) {
        for (int i = 0; i < 4; i++) c[i] = a[i] + (b[i] - a[i]) * t;
        if (da < 0) memcpy(a, c, sizeof c); else memcpy(b, c, sizeof c);
    }
    double x0 = (a[0] / a[3] * 0.5 + 0.5) * G.w, y0 = (0.5 - a[1] / a[3] * 0.5) * G.h, z0 = a[2] / a[3];
    double x1 = (b[0] / b[3] * 0.5 + 0.5) * G.w, y1 = (0.5 - b[1] / b[3] * 0.5) * G.h, z1 = b[2] / b[3];
    double len = fmax(fabs(x1 - x0), fabs(y1 - y0));
    if (len > 20000) return;
    int steps = (int)ceil(len) + 1;
    for (int i = 0; i <= steps; i++) {
        double s = (double)i / steps;
        int x = (int)floor(x0 + (x1 - x0) * s), y = (int)floor(y0 + (y1 - y0) * s);
        double z = z0 + (z1 - z0) * s;
        if ((unsigned)x >= (unsigned)G.w || (unsigned)y >= (unsigned)G.h) continue;
        if (z <= 1.0 && (float)z <= G.depth[y * G.w + x] + 1e-4f) G.px[y * G.w + x] = col;
    }
}

/* ---------- natives ---------- */
static void mvp_matrix(double *out) {
    prepare_camera();
    double vm_[16];
    m_mul(V, M, vm_);
    m_mul(Pm, vm_, out);
}

static Value n_draw_mesh(int argc, Value *a) {
    need_canvas();
    if (!IS_OBJ(a[0], O_MESH)) loom_error(0, "draw_mesh() argument 1 must be a mesh, got %s", type_name(a[0]));
    ObjMesh *m = (ObjMesh *)a[0].as.o;
    uint32_t base = argc > 1 ? gfx_color(a, 1, "draw_mesh") : 0xFFFFFF;
    double mvp[16], cof[3][3];
    mvp_matrix(mvp);
    cofactor3(M, cof);
    Value shader = NIL_V;
    Value *slot = env_find(vm.globals, intern("$shader", 7));
    if (slot) shader = *slot;
    Vx *vs = malloc((size_t)m->nv * sizeof(Vx));
    for (int i = 0; i < m->nv; i++) {
        const double *p = m->pos + i * 3, *nn = m->nrm + i * 3;
        xform(mvp, p[0], p[1], p[2], vs[i].c);
        double w4[4];
        xform(M, p[0], p[1], p[2], w4);
        memcpy(vs[i].w, w4, 3 * sizeof(double));
        for (int r = 0; r < 3; r++) vs[i].n[r] = cof[r][0] * nn[0] + cof[r][1] * nn[1] + cof[r][2] * nn[2];
        vs[i].uv[0] = m->uv[i * 2]; vs[i].uv[1] = m->uv[i * 2 + 1];
    }
    for (int t = 0; t < m->nt; t++) {
        const int *ix = m->idx + t * 3;
        if (wire) {
            double a0[4], b0[4], c0[4];
            memcpy(a0, vs[ix[0]].c, sizeof a0); memcpy(b0, vs[ix[1]].c, sizeof b0); memcpy(c0, vs[ix[2]].c, sizeof c0);
            double a1[4], b1[4], c1[4];
            memcpy(a1, a0, sizeof a1); memcpy(b1, b0, sizeof b1); memcpy(c1, c0, sizeof c1);
            line_clip(a0, b0, base);
            line_clip(b1, c0, base);
            line_clip(c1, a1, base);
            continue;
        }
        Vx tri[3] = {vs[ix[0]], vs[ix[1]], vs[ix[2]]}, poly[4];
        int n = clip_near(tri, poly);
        for (int k = 1; k + 1 < n; k++) raster(&poly[0], &poly[k], &poly[k + 1], base, shader);
    }
    free(vs);
    return NIL_V;
}

static Value n_camera(int argc, Value *a) {
    set_camera(gfx_num(a, 0, "camera"), gfx_num(a, 1, "camera"), gfx_num(a, 2, "camera"),
               gfx_num(a, 3, "camera"), gfx_num(a, 4, "camera"), gfx_num(a, 5, "camera"), argc > 6 ? gfx_num(a, 6, "camera") : 60);
    return NIL_V;
}
static Value n_light(int argc, Value *a) {
    (void)argc;
    double x = gfx_num(a, 0, "light"), y = gfx_num(a, 1, "light"), z = gfx_num(a, 2, "light"), l = sqrt(x*x + y*y + z*z);
    if (l < 1e-9) loom_error(0, "light() direction cannot be zero");
    Ldir[0] = x / l; Ldir[1] = y / l; Ldir[2] = z / l;
    return NIL_V;
}
static Value n_ambient(int argc, Value *a) { (void)argc; ambient = fmin(1, fmax(0, gfx_num(a, 0, "ambient"))); return NIL_V; }
static Value n_lighting(int argc, Value *a) { (void)argc; lighting = truthy(a[0]); return NIL_V; }
static Value n_cull(int argc, Value *a) { (void)argc; cull = truthy(a[0]); return NIL_V; }
static Value n_wireframe(int argc, Value *a) { (void)argc; wire = truthy(a[0]); return NIL_V; }
static Value n_fog(int argc, Value *a) {
    if (argc == 1 && a[0].t == V_NIL) { fog_on = false; return NIL_V; }
    if (argc != 3) loom_error(0, "fog() takes (color, near, far) or (nil)");
    fog_col = gfx_color(a, 0, "fog");
    fog_near = gfx_num(a, 1, "fog");
    fog_far = gfx_num(a, 2, "fog");
    if (fog_far <= fog_near) fog_far = fog_near + 1e-6;
    fog_on = true;
    return NIL_V;
}
static Value n_mesh_shader(int argc, Value *a) {
    (void)argc;
    if (a[0].t != V_NIL && !IS_OBJ(a[0], O_CLOSURE)) loom_error(0, "mesh_shader() needs a function or nil, got %s", type_name(a[0]));
    gfx_define("$shader", a[0]);
    return NIL_V;
}

static Value n_identity(int argc, Value *a) { (void)argc; (void)a; m_ident(M); return NIL_V; }
static Value n_translate(int argc, Value *a) {
    (void)argc;
    double t[16];
    m_ident(t);
    t[12] = gfx_num(a, 0, "translate"); t[13] = gfx_num(a, 1, "translate"); t[14] = gfx_num(a, 2, "translate");
    m_mul(M, t, M);
    return NIL_V;
}
static Value n_scale(int argc, Value *a) {
    double t[16];
    m_ident(t);
    double sx = gfx_num(a, 0, "scale");
    t[0] = sx; t[5] = argc > 1 ? gfx_num(a, 1, "scale") : sx; t[10] = argc > 2 ? gfx_num(a, 2, "scale") : sx;
    m_mul(M, t, M);
    return NIL_V;
}
static Value rotate_axis(Value *a, int axis, const char *fn) {
    double ang = gfx_num(a, 0, fn), c = cos(ang), s = sin(ang), t[16];
    m_ident(t);
    if (axis == 0) { t[5] = c; t[9] = -s; t[6] = s; t[10] = c; }
    else if (axis == 1) { t[0] = c; t[8] = s; t[2] = -s; t[10] = c; }
    else { t[0] = c; t[4] = -s; t[1] = s; t[5] = c; }
    m_mul(M, t, M);
    return NIL_V;
}
static Value n_rotate_x(int argc, Value *a) { (void)argc; return rotate_axis(a, 0, "rotate_x"); }
static Value n_rotate_y(int argc, Value *a) { (void)argc; return rotate_axis(a, 1, "rotate_y"); }
static Value n_rotate_z(int argc, Value *a) { (void)argc; return rotate_axis(a, 2, "rotate_z"); }
static Value n_push_matrix(int argc, Value *a) { (void)argc; (void)a; if (sp >= 32) loom_error(0, "matrix stack overflow"); memcpy(MS[sp++], M, sizeof M); return NIL_V; }
static Value n_pop_matrix(int argc, Value *a) { (void)argc; (void)a; if (sp == 0) loom_error(0, "pop_matrix() without push_matrix()"); memcpy(M, MS[--sp], sizeof M); return NIL_V; }

static int opt_int(Value *a, int argc, int i, int def, int lo, int hi, const char *fn) {
    if (argc <= i) return def;
    int v = (int)gfx_num(a, i, fn);
    return v < lo ? lo : v > hi ? hi : v;
}
static Value n_cube(int argc, Value *a) { (void)argc; (void)a; return OBJ_V(make_cube()); }
static Value n_sphere(int argc, Value *a) { return OBJ_V(make_sphere(opt_int(a, argc, 0, 16, 3, 96, "sphere"))); }
static Value n_plane(int argc, Value *a) { return OBJ_V(make_plane(opt_int(a, argc, 0, 1, 1, 128, "plane"))); }
static Value n_cone(int argc, Value *a) { return OBJ_V(make_cone(opt_int(a, argc, 0, 16, 3, 96, "cone"))); }
static Value n_cylinder(int argc, Value *a) { return OBJ_V(make_cylinder(opt_int(a, argc, 0, 16, 3, 96, "cylinder"))); }
static Value n_torus(int argc, Value *a) {
    double r = argc > 2 ? gfx_num(a, 2, "torus") : 0.15;
    return OBJ_V(make_torus(opt_int(a, argc, 0, 32, 3, 96, "torus"), opt_int(a, argc, 1, 16, 3, 64, "torus"), r < 0.01 ? 0.01 : r > 0.45 ? 0.45 : r));
}

/* mesh(vertices, triangles): flat-shaded mesh from lists, vertices [[x,y,z],...], triangles [[a,b,c],...] (counter-clockwise) */
static Value n_mesh(int argc, Value *a) {
    (void)argc;
    if (!IS_OBJ(a[0], O_LIST) || !IS_OBJ(a[1], O_LIST)) loom_error(0, "mesh() needs a list of vertices and a list of triangles");
    ObjList *vl = (ObjList *)a[0].as.o, *tl = (ObjList *)a[1].as.o;
    MB b = {0};
    for (int t = 0; t < tl->len; t++) {
        if (!IS_OBJ(tl->items[t], O_LIST) || ((ObjList *)tl->items[t].as.o)->len != 3) { free(b.p); free(b.n); free(b.u); free(b.ix); loom_error(0, "mesh(): triangle %d must be a list of 3 vertex indices", t); }
        ObjList *tri = (ObjList *)tl->items[t].as.o;
        double p[3][3];
        for (int k = 0; k < 3; k++) {
            Value iv = tri->items[k];
            int vi = iv.t == V_NUM ? (int)iv.as.n : -1;
            if (vi < 0 || vi >= vl->len || !IS_OBJ(vl->items[vi], O_LIST) || ((ObjList *)vl->items[vi].as.o)->len < 3) { free(b.p); free(b.n); free(b.u); free(b.ix); loom_error(0, "mesh(): bad vertex index in triangle %d", t); }
            ObjList *pv = (ObjList *)vl->items[vi].as.o;
            for (int c = 0; c < 3; c++) {
                if (pv->items[c].t != V_NUM) { free(b.p); free(b.n); free(b.u); free(b.ix); loom_error(0, "mesh(): vertex coordinates must be numbers"); }
                p[k][c] = pv->items[c].as.n;
            }
        }
        double e1[3], e2[3], f[3];
        for (int c = 0; c < 3; c++) { e1[c] = p[1][c] - p[0][c]; e2[c] = p[2][c] - p[0][c]; }
        f[0] = e1[1]*e2[2] - e1[2]*e2[1]; f[1] = e1[2]*e2[0] - e1[0]*e2[2]; f[2] = e1[0]*e2[1] - e1[1]*e2[0];
        double l = sqrt(f[0]*f[0] + f[1]*f[1] + f[2]*f[2]);
        if (l > 1e-12) { f[0] /= l; f[1] /= l; f[2] /= l; }
        int base = b.nv;
        for (int k = 0; k < 3; k++) mb_v(&b, p[k][0], p[k][1], p[k][2], f[0], f[1], f[2], k == 1, k == 2);
        mb_t(&b, base, base + 1, base + 2);
    }
    return OBJ_V(mb_done(&b, false));
}

static Value n_point3(int argc, Value *a) {
    double mvp[16], c[4];
    mvp_matrix(mvp);
    xform(mvp, gfx_num(a, 0, "point3"), gfx_num(a, 1, "point3"), gfx_num(a, 2, "point3"), c);
    uint32_t col = gfx_color(a, 3, "point3");
    int size = argc > 4 ? (int)gfx_num(a, 4, "point3") : 1;
    if (c[2] + c[3] < 0 || c[3] <= 0) return NIL_V;
    double z = c[2] / c[3];
    int x = (int)floor((c[0] / c[3] * 0.5 + 0.5) * G.w), y = (int)floor((0.5 - c[1] / c[3] * 0.5) * G.h);
    if ((unsigned)x >= (unsigned)G.w || (unsigned)y >= (unsigned)G.h || z > 1) return NIL_V;
    if ((float)z >= G.depth[y * G.w + x]) return NIL_V;
    G.depth[y * G.w + x] = (float)z;
    for (int j = 0; j < size; j++) for (int i = 0; i < size; i++) gfx_plot(x + i - size / 2, y + j - size / 2, col);
    return NIL_V;
}

static Value n_line3(int argc, Value *a) {
    (void)argc;
    double mvp[16], p[4], q[4];
    mvp_matrix(mvp);
    xform(mvp, gfx_num(a, 0, "line3"), gfx_num(a, 1, "line3"), gfx_num(a, 2, "line3"), p);
    xform(mvp, gfx_num(a, 3, "line3"), gfx_num(a, 4, "line3"), gfx_num(a, 5, "line3"), q);
    line_clip(p, q, gfx_color(a, 6, "line3"));
    return NIL_V;
}

/* project(x, y, z) -> [screen_x, screen_y, depth] or nil when behind the camera */
static Value n_project(int argc, Value *a) {
    (void)argc;
    double mvp[16], c[4];
    mvp_matrix(mvp);
    xform(mvp, gfx_num(a, 0, "project"), gfx_num(a, 1, "project"), gfx_num(a, 2, "project"), c);
    if (c[3] <= 1e-9 || c[2] + c[3] < 0) return NIL_V;
    ObjList *l = new_list(3);
    l->items[l->len++] = NUM_V((c[0] / c[3] * 0.5 + 0.5) * G.w);
    l->items[l->len++] = NUM_V((0.5 - c[1] / c[3] * 0.5) * G.h);
    l->items[l->len++] = NUM_V(c[2] / c[3]);
    return OBJ_V(l);
}

static const struct { const char *name; int min, max; NativeFn fn; } G3D_BUILTINS[] = {
    {"camera", 6, 7, n_camera}, {"light", 3, 3, n_light}, {"ambient", 1, 1, n_ambient}, {"lighting", 1, 1, n_lighting},
    {"cull", 1, 1, n_cull}, {"wireframe", 1, 1, n_wireframe}, {"fog", 1, 3, n_fog}, {"mesh_shader", 1, 1, n_mesh_shader},
    {"identity", 0, 0, n_identity}, {"translate", 3, 3, n_translate}, {"scale", 1, 3, n_scale},
    {"rotate_x", 1, 1, n_rotate_x}, {"rotate_y", 1, 1, n_rotate_y}, {"rotate_z", 1, 1, n_rotate_z},
    {"push_matrix", 0, 0, n_push_matrix}, {"pop_matrix", 0, 0, n_pop_matrix},
    {"cube", 0, 0, n_cube}, {"sphere", 0, 1, n_sphere}, {"plane", 0, 1, n_plane}, {"cone", 0, 1, n_cone},
    {"cylinder", 0, 1, n_cylinder}, {"torus", 0, 3, n_torus}, {"mesh", 2, 2, n_mesh}, {"draw_mesh", 1, 2, n_draw_mesh},
    {"point3", 4, 5, n_point3}, {"line3", 7, 7, n_line3}, {"project", 3, 3, n_project},
};

void install_3d_builtins(void) {
    for (size_t i = 0; i < sizeof G3D_BUILTINS / sizeof *G3D_BUILTINS; i++) {
        ObjNative *n = (ObjNative *)alloc_obj(sizeof(ObjNative), O_NATIVE, true);
        n->name = G3D_BUILTINS[i].name;
        n->min = G3D_BUILTINS[i].min;
        n->max = G3D_BUILTINS[i].max;
        n->fn = G3D_BUILTINS[i].fn;
        gfx_define(n->name, OBJ_V(n));
    }
}
