/* Native functions available to every Loom program. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "loom.h"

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
    loom_error(0, "len() needs a string or list, got %s", type_name(a[0]));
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
    for (size_t i = 0; i < sizeof BUILTINS / sizeof *BUILTINS; i++) {
        ObjNative *n = (ObjNative *)alloc_obj(sizeof(ObjNative), O_NATIVE, true);
        n->name = BUILTINS[i].name;
        n->min = BUILTINS[i].min;
        n->max = BUILTINS[i].max;
        n->fn = BUILTINS[i].fn;
        env_define(vm.globals, intern(n->name, (int)strlen(n->name)), OBJ_V(n));
    }
}
