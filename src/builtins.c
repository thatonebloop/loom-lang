/* Native functions available to every Loom program. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "loom.h"
#include "gfx.h"

static double num_arg(Value *a, int i, const char *fn) {
    if (a[i].t != V_NUM) loom_error(0, "%s() argument %d must be a number, got %s", fn, i + 1, type_name(a[i]));
    return a[i].as.n;
}
static ObjString *str_arg(Value *a, int i, const char *fn) {
    if (!IS_OBJ(a[i], O_STR)) loom_error(0, "%s() argument %d must be a string, got %s", fn, i + 1, type_name(a[i]));
    return (ObjString *)a[i].as.o;
}
static ObjList *list_arg(Value *a, int i, const char *fn) {
    if (!IS_OBJ(a[i], O_LIST)) loom_error(0, "%s() argument %d must be a list, got %s", fn, i + 1, type_name(a[i]));
    return (ObjList *)a[i].as.o;
}

static void root(Value v) {
    if (vm.top >= vm.stack + STACK_MAX) loom_error(0, "stack overflow");
    *vm.top++ = v;
}

/* ---- I/O ---- */
static void emit_args(int argc, Value *a, bool newline) {
    Buf b = {0};
    for (int i = 0; i < argc; i++) {
        if (i) buf_add(&b, " ", 1);
        show_value(&b, a[i], false, 0);
    }
    if (newline) buf_add(&b, "\n", 1);
    if (b.len) fwrite(b.d, 1, (size_t)b.len, stdout);
    buf_free(&b);
}
static Value n_print(int argc, Value *a) { emit_args(argc, a, true); return NIL_V; }
static Value n_write(int argc, Value *a) { emit_args(argc, a, false); return NIL_V; }

static Value n_input(int argc, Value *a) {
    if (argc) { Buf b = {0}; show_value(&b, a[0], false, 0); fputs(b.d, stdout); buf_free(&b); fflush(stdout); }
    Buf line = {0};
    int c;
    bool any = false;
    while ((c = getchar()) != EOF) { any = true; if (c == '\n') break; char ch = (char)c; buf_add(&line, &ch, 1); }
    if (!any) return NIL_V;
    Value r = OBJ_V(new_string(line.d ? line.d : "", line.len));
    buf_free(&line);
    return r;
}

static Value n_exit(int argc, Value *a) {
    fflush(stdout);
    gfx_shutdown();
    exit(argc ? (int)num_arg(a, 0, "exit") : 0);
}

static Value n_assert(int argc, Value *a) {
    if (truthy(a[0])) return NIL_V;
    if (argc > 1) { Buf b = {0}; show_value(&b, a[1], false, 0); loom_error(0, "assertion failed: %s", b.d); }
    loom_error(0, "assertion failed");
}

/* ---- values ---- */
static Value n_len(int argc, Value *a) {
    (void)argc;
    if (IS_OBJ(a[0], O_STR)) return NUM_V(((ObjString *)a[0].as.o)->len);
    if (IS_OBJ(a[0], O_LIST)) return NUM_V(((ObjList *)a[0].as.o)->len);
    if (IS_OBJ(a[0], O_MAP)) return NUM_V(((ObjMap *)a[0].as.o)->len);
    loom_error(0, "len() needs a string, list or map, got %s", type_name(a[0]));
}
static Value n_type(int argc, Value *a) { (void)argc; const char *t = type_name(a[0]); return OBJ_V(new_string(t, (int)strlen(t))); }
static Value n_str(int argc, Value *a) {
    (void)argc;
    Buf b = {0};
    show_value(&b, a[0], false, 0);
    Value r = OBJ_V(new_string(b.d ? b.d : "", b.len));
    buf_free(&b);
    return r;
}
static Value n_num(int argc, Value *a) {
    (void)argc;
    if (a[0].t == V_NUM) return a[0];
    ObjString *s = str_arg(a, 0, "num");
    char *end;
    double d = strtod(s->chars, &end);
    if (s->len == 0 || *end != '\0') loom_error(0, "cannot convert \"%s\" to a number", s->chars);
    return NUM_V(d);
}
static Value n_chr(int argc, Value *a) {
    (void)argc;
    char c = (char)(int)num_arg(a, 0, "chr");
    return OBJ_V(new_string(&c, 1));
}
static Value n_ord(int argc, Value *a) {
    (void)argc;
    ObjString *s = str_arg(a, 0, "ord");
    if (s->len == 0) loom_error(0, "ord() of empty string");
    return NUM_V((unsigned char)s->chars[0]);
}

/* ---- math ---- */
static Value n_sqrt(int argc, Value *a) { (void)argc; double d = num_arg(a, 0, "sqrt"); if (d < 0) loom_error(0, "sqrt() of negative number"); return NUM_V(sqrt(d)); }
static Value n_floor(int argc, Value *a) { (void)argc; return NUM_V(floor(num_arg(a, 0, "floor"))); }
static Value n_abs(int argc, Value *a) { (void)argc; return NUM_V(fabs(num_arg(a, 0, "abs"))); }
static Value n_pow(int argc, Value *a) { (void)argc; return NUM_V(pow(num_arg(a, 0, "pow"), num_arg(a, 1, "pow"))); }
static Value n_clock(int argc, Value *a) { (void)argc; (void)a; return NUM_V((double)clock() / CLOCKS_PER_SEC); }

/* ---- lists ---- */
static Value n_push(int argc, Value *a) { (void)argc; list_push(list_arg(a, 0, "push"), a[1]); return a[0]; }
static Value n_pop(int argc, Value *a) {
    (void)argc;
    ObjList *l = list_arg(a, 0, "pop");
    if (!l->len) loom_error(0, "pop() from empty list");
    return l->items[--l->len];
}
static Value n_range(int argc, Value *a) {
    double lo = 0, hi, step = 1;
    if (argc == 1) hi = num_arg(a, 0, "range");
    else { lo = num_arg(a, 0, "range"); hi = num_arg(a, 1, "range"); if (argc == 3) step = num_arg(a, 2, "range"); }
    if (step == 0) loom_error(0, "range() step cannot be zero");
    double count = step > 0 ? ceil((hi - lo) / step) : ceil((lo - hi) / -step);
    if (count < 0) count = 0;
    if (count > 5e7) loom_error(0, "range() too large");
    ObjList *l = new_list((int)count);
    for (int i = 0; i < (int)count; i++) l->items[l->len++] = NUM_V(lo + i * step);
    return OBJ_V(l);
}

/* ---- higher-order ---- */
static Value n_map(int argc, Value *a) {
    (void)argc;
    ObjList *xs = list_arg(a, 1, "map");
    ObjList *out = new_list(xs->len);
    root(OBJ_V(out));
    for (int i = 0; i < xs->len; i++) {
        Value arg = xs->items[i];
        list_push(out, vm_call(a[0], 1, &arg));
    }
    vm.top--;
    return OBJ_V(out);
}
static Value n_filter(int argc, Value *a) {
    (void)argc;
    ObjList *xs = list_arg(a, 1, "filter");
    ObjList *out = new_list(0);
    root(OBJ_V(out));
    for (int i = 0; i < xs->len; i++) {
        Value arg = xs->items[i];
        if (truthy(vm_call(a[0], 1, &arg))) list_push(out, arg);
    }
    vm.top--;
    return OBJ_V(out);
}
static Value n_reduce(int argc, Value *a) {
    (void)argc;
    ObjList *xs = list_arg(a, 1, "reduce");
    Value acc = a[2];
    for (int i = 0; i < xs->len; i++) {
        Value args[2] = {acc, xs->items[i]};
        acc = vm_call(a[0], 2, args);
    }
    return acc;
}

typedef struct { Value key, val; } Pair;

static int cmp_vals(Value x, Value y) {
    if (x.t == V_NUM && y.t == V_NUM) return (x.as.n > y.as.n) - (x.as.n < y.as.n);
    if (IS_OBJ(x, O_STR) && IS_OBJ(y, O_STR)) {
        ObjString *s = (ObjString *)x.as.o, *t = (ObjString *)y.as.o;
        int n = s->len < t->len ? s->len : t->len;
        int c = memcmp(s->chars, t->chars, (size_t)n);
        return c ? c : s->len - t->len;
    }
    loom_error(0, "sort() cannot compare %s and %s", type_name(x), type_name(y));
}

static void merge_sort(Pair *v, Pair *tmp, int n) {
    if (n < 2) return;
    int m = n / 2;
    merge_sort(v, tmp, m);
    merge_sort(v + m, tmp, n - m);
    int i = 0, j = m, k = 0;
    while (i < m && j < n) tmp[k++] = cmp_vals(v[j].key, v[i].key) < 0 ? v[j++] : v[i++];
    while (i < m) tmp[k++] = v[i++];
    while (j < n) tmp[k++] = v[j++];
    memcpy(v, tmp, (size_t)n * sizeof(Pair));
}

static Value n_sort(int argc, Value *a) {
    ObjList *xs = list_arg(a, 0, "sort");
    int n = xs->len;
    ObjList *out = new_list(n);
    root(OBJ_V(out));
    for (int i = 0; i < n; i++) out->items[out->len++] = xs->items[i];
    ObjList *keys = out;
    if (argc > 1) {
        keys = new_list(n);
        root(OBJ_V(keys));
        for (int i = 0; i < n; i++) { Value arg = out->items[i]; list_push(keys, vm_call(a[1], 1, &arg)); }
    }
    size_t cnt = (size_t)n + 1;
    Pair *pairs = malloc(cnt * sizeof(Pair)), *tmp = malloc(cnt * sizeof(Pair));
    for (int i = 0; i < n; i++) pairs[i] = (Pair){keys->items[i], out->items[i]};
    merge_sort(pairs, tmp, n);
    for (int i = 0; i < n; i++) out->items[i] = pairs[i].val;
    free(pairs);
    free(tmp);
    vm.top -= argc > 1 ? 2 : 1;
    return OBJ_V(out);
}

/* ---- strings ---- */
static Value n_join(int argc, Value *a) {
    ObjList *xs = list_arg(a, 0, "join");
    ObjString *sep = argc > 1 ? str_arg(a, 1, "join") : NULL;
    Buf b = {0};
    for (int i = 0; i < xs->len; i++) {
        if (i && sep) buf_add(&b, sep->chars, sep->len);
        show_value(&b, xs->items[i], false, 0);
    }
    Value r = OBJ_V(new_string(b.d ? b.d : "", b.len));
    buf_free(&b);
    return r;
}
static Value n_split(int argc, Value *a) {
    ObjString *s = str_arg(a, 0, "split");
    ObjString *sep = argc > 1 ? str_arg(a, 1, "split") : NULL;
    int sl = sep ? sep->len : 1;
    const char *sp = sep ? sep->chars : " ";
    if (sl == 0) loom_error(0, "split() separator cannot be empty");
    ObjList *out = new_list(0);
    root(OBJ_V(out));
    int start = 0;
    for (int i = 0; i + sl <= s->len; ) {
        if (memcmp(s->chars + i, sp, (size_t)sl) == 0) {
            list_push(out, OBJ_V(new_string(s->chars + start, i - start)));
            i += sl;
            start = i;
        } else {
            i++;
        }
    }
    list_push(out, OBJ_V(new_string(s->chars + start, s->len - start)));
    vm.top--;
    return OBJ_V(out);
}
static Value n_substr(int argc, Value *a) {
    ObjString *s = str_arg(a, 0, "substr");
    int start = (int)num_arg(a, 1, "substr");
    int len = argc > 2 ? (int)num_arg(a, 2, "substr") : s->len - start;
    if (start < 0) start = 0;
    if (start > s->len) start = s->len;
    if (len < 0) len = 0;
    if (start + len > s->len) len = s->len - start;
    return OBJ_V(new_string(s->chars + start, len));
}


/* ---- maps ---- */
static ObjMap *map_arg(Value *a, int i, const char *fn) {
    if (!IS_OBJ(a[i], O_MAP)) loom_error(0, "%s() argument %d must be a map, got %s", fn, i + 1, type_name(a[i]));
    return (ObjMap *)a[i].as.o;
}
static Value n_keys(int argc, Value *a) {
    (void)argc;
    ObjMap *m = map_arg(a, 0, "keys");
    ObjList *l = new_list(m->len);
    for (int i = 0; i < m->len; i++) l->items[l->len++] = m->keys[i];
    return OBJ_V(l);
}
static Value n_values(int argc, Value *a) {
    (void)argc;
    ObjMap *m = map_arg(a, 0, "values");
    ObjList *l = new_list(m->len);
    for (int i = 0; i < m->len; i++) l->items[l->len++] = m->vals[i];
    return OBJ_V(l);
}
static Value n_has(int argc, Value *a) {
    (void)argc;
    bool found;
    map_get(map_arg(a, 0, "has"), a[1], &found);
    return BOOL_V(found);
}
static Value n_del(int argc, Value *a) { (void)argc; return BOOL_V(map_delete(map_arg(a, 0, "del"), a[1])); }
static Value n_copy(int argc, Value *a) {
    (void)argc;
    if (IS_OBJ(a[0], O_LIST)) {
        ObjList *x = (ObjList *)a[0].as.o, *l = new_list(x->len);
        for (int i = 0; i < x->len; i++) l->items[l->len++] = x->items[i];
        return OBJ_V(l);
    }
    ObjMap *x = map_arg(a, 0, "copy"), *m = new_map();
    root(OBJ_V(m));
    for (int i = 0; i < x->len; i++) map_set(m, x->keys[i], x->vals[i]);
    vm.top--;
    return OBJ_V(m);
}

/* ---- math ---- */
#define MATH1(name, expr) static Value n_##name(int argc, Value *a) { (void)argc; double x = num_arg(a, 0, #name); return NUM_V(expr); }
MATH1(sin, sin(x)) MATH1(cos, cos(x)) MATH1(tan, tan(x)) MATH1(asin, asin(x)) MATH1(acos, acos(x))
MATH1(atan, atan(x)) MATH1(exp, exp(x)) MATH1(log, log(x)) MATH1(ceil, ceil(x)) MATH1(round, floor(x + 0.5))
MATH1(fract, x - floor(x)) MATH1(sign, (x > 0) - (x < 0))
static Value n_atan2(int argc, Value *a) { (void)argc; return NUM_V(atan2(num_arg(a, 0, "atan2"), num_arg(a, 1, "atan2"))); }
static Value n_min(int argc, Value *a) { double m = num_arg(a, 0, "min"); for (int i = 1; i < argc; i++) { double v = num_arg(a, i, "min"); if (v < m) m = v; } return NUM_V(m); }
static Value n_max(int argc, Value *a) { double m = num_arg(a, 0, "max"); for (int i = 1; i < argc; i++) { double v = num_arg(a, i, "max"); if (v > m) m = v; } return NUM_V(m); }
static Value n_clamp(int argc, Value *a) { (void)argc; double x = num_arg(a, 0, "clamp"), lo = num_arg(a, 1, "clamp"), hi = num_arg(a, 2, "clamp"); return NUM_V(x < lo ? lo : x > hi ? hi : x); }
static Value n_lerp(int argc, Value *a) { (void)argc; double x = num_arg(a, 0, "lerp"), y = num_arg(a, 1, "lerp"), t = num_arg(a, 2, "lerp"); return NUM_V(x + (y - x) * t); }
static Value n_smoothstep(int argc, Value *a) {
    (void)argc;
    double e0 = num_arg(a, 0, "smoothstep"), e1 = num_arg(a, 1, "smoothstep"), x = num_arg(a, 2, "smoothstep");
    double t = e1 == e0 ? 0 : (x - e0) / (e1 - e0);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return NUM_V(t * t * (3 - 2 * t));
}

/* deterministic xorshift64* generator */
static uint64_t rng_state = 0x2545F4914F6CDD1DULL;
static uint64_t rng_next(void) {
    rng_state ^= rng_state >> 12; rng_state ^= rng_state << 25; rng_state ^= rng_state >> 27;
    return rng_state * 0x2545F4914F6CDD1DULL;
}
void loom_seed(uint64_t s) { rng_state = s ? s * 0x9E3779B97F4A7C15ULL | 1 : 1; for (int i = 0; i < 4; i++) rng_next(); }
static Value n_seed(int argc, Value *a) { (void)argc; loom_seed((uint64_t)num_arg(a, 0, "seed")); return NIL_V; }
static Value n_rand(int argc, Value *a) { (void)argc; (void)a; return NUM_V((double)(rng_next() >> 11) / 9007199254740992.0); }
static Value n_rand_int(int argc, Value *a) {
    (void)argc;
    double n = num_arg(a, 0, "rand_int");
    if (n < 1) loom_error(0, "rand_int() needs a positive limit");
    return NUM_V((double)(rng_next() % (uint64_t)n));
}

/* 3D value noise in [0, 1], smooth, deterministic */
static double lattice(int x, int y, int z) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (double)(h & 0xFFFFFF) / 16777215.0;
}
static double fade(double t) { return t * t * t * (t * (t * 6 - 15) + 10); }
static Value n_noise(int argc, Value *a) {
    double x = num_arg(a, 0, "noise"), y = argc > 1 ? num_arg(a, 1, "noise") : 0, z = argc > 2 ? num_arg(a, 2, "noise") : 0;
    double fx = floor(x), fy = floor(y), fz = floor(z);
    int ix = (int)fx, iy = (int)fy, iz = (int)fz;
    double u = fade(x - fx), v = fade(y - fy), w = fade(z - fz);
    double c[2][2][2];
    for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) for (int k = 0; k < 2; k++) c[i][j][k] = lattice(ix + i, iy + j, iz + k);
#define LP(p, q, t) ((p) + ((q) - (p)) * (t))
    double x00 = LP(c[0][0][0], c[1][0][0], u), x10 = LP(c[0][1][0], c[1][1][0], u);
    double x01 = LP(c[0][0][1], c[1][0][1], u), x11 = LP(c[0][1][1], c[1][1][1], u);
    return NUM_V(LP(LP(x00, x10, v), LP(x01, x11, v), w));
#undef LP
}

static const struct { const char *name; int min, max; NativeFn fn; } MATH_BUILTINS[] = {
    {"keys", 1, 1, n_keys}, {"values", 1, 1, n_values}, {"has", 2, 2, n_has}, {"del", 2, 2, n_del}, {"copy", 1, 1, n_copy},
    {"sin", 1, 1, n_sin}, {"cos", 1, 1, n_cos}, {"tan", 1, 1, n_tan}, {"asin", 1, 1, n_asin}, {"acos", 1, 1, n_acos},
    {"atan", 1, 1, n_atan}, {"atan2", 2, 2, n_atan2}, {"exp", 1, 1, n_exp}, {"log", 1, 1, n_log},
    {"ceil", 1, 1, n_ceil}, {"round", 1, 1, n_round}, {"fract", 1, 1, n_fract}, {"sign", 1, 1, n_sign},
    {"min", 1, -1, n_min}, {"max", 1, -1, n_max}, {"clamp", 3, 3, n_clamp}, {"lerp", 3, 3, n_lerp},
    {"smoothstep", 3, 3, n_smoothstep}, {"seed", 1, 1, n_seed}, {"rand", 0, 0, n_rand}, {"rand_int", 1, 1, n_rand_int},
    {"noise", 1, 3, n_noise},
};

void install_math_builtins(void) {
    for (size_t i = 0; i < sizeof MATH_BUILTINS / sizeof *MATH_BUILTINS; i++) {
        ObjNative *n = (ObjNative *)alloc_obj(sizeof(ObjNative), O_NATIVE, true);
        n->name = MATH_BUILTINS[i].name;
        n->min = MATH_BUILTINS[i].min;
        n->max = MATH_BUILTINS[i].max;
        n->fn = MATH_BUILTINS[i].fn;
        env_define(vm.globals, intern(n->name, (int)strlen(n->name)), OBJ_V(n));
    }
    env_define(vm.globals, intern("PI", 2), NUM_V(3.14159265358979323846));
    env_define(vm.globals, intern("TAU", 3), NUM_V(6.28318530717958647692));
}

static const struct { const char *name; int min, max; NativeFn fn; } BUILTINS[] = {
    {"print", 0, -1, n_print}, {"write", 0, -1, n_write}, {"input", 0, 1, n_input},
    {"exit", 0, 1, n_exit}, {"assert", 1, 2, n_assert},
    {"len", 1, 1, n_len}, {"type", 1, 1, n_type}, {"str", 1, 1, n_str}, {"num", 1, 1, n_num},
    {"chr", 1, 1, n_chr}, {"ord", 1, 1, n_ord},
    {"sqrt", 1, 1, n_sqrt}, {"floor", 1, 1, n_floor}, {"abs", 1, 1, n_abs}, {"pow", 2, 2, n_pow},
    {"clock", 0, 0, n_clock},
    {"push", 2, 2, n_push}, {"pop", 1, 1, n_pop}, {"range", 1, 3, n_range},
    {"map", 2, 2, n_map}, {"filter", 2, 2, n_filter}, {"reduce", 3, 3, n_reduce},
    {"sort", 1, 2, n_sort},
    {"join", 1, 2, n_join}, {"split", 1, 2, n_split}, {"substr", 2, 3, n_substr},
};

void install_builtins(void) {
    install_math_builtins();
    for (size_t i = 0; i < sizeof BUILTINS / sizeof *BUILTINS; i++) {
        ObjNative *n = (ObjNative *)alloc_obj(sizeof(ObjNative), O_NATIVE, true);
        n->name = BUILTINS[i].name;
        n->min = BUILTINS[i].min;
        n->max = BUILTINS[i].max;
        n->fn = BUILTINS[i].fn;
        env_define(vm.globals, intern(n->name, (int)strlen(n->name)), OBJ_V(n));
    }
    install_gfx_builtins();
    install_3d_builtins();
}
