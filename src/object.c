/* Heap objects, interning, printing and the mark-and-sweep garbage collector. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "loom.h"

VM vm;

void loom_error(int line, const char *fmt, ...) {
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (line <= 0) line = vm.cur_line;
    if (line > 0) snprintf(vm.err, sizeof vm.err, "[line %d] %s", line, msg);
    else snprintf(vm.err, sizeof vm.err, "%s", msg);
    longjmp(vm.jb, 1);
}

static void *xalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("loom: out of memory\n", stderr); exit(1); }
    return p;
}

static void *xrealloc(void *p, size_t n) {
    p = realloc(p, n ? n : 1);
    if (!p) { fputs("loom: out of memory\n", stderr); exit(1); }
    return p;
}

/* ---------- text buffer ---------- */
void buf_add(Buf *b, const char *s, int n) {
    if (b->len + n + 1 > b->cap) {
        b->cap = (b->len + n + 1) * 2;
        b->d = xrealloc(b->d, (size_t)b->cap);
    }
    memcpy(b->d + b->len, s, (size_t)n);
    b->len += n;
    b->d[b->len] = '\0';
}

void buf_free(Buf *b) { free(b->d); b->d = NULL; b->len = b->cap = 0; }

/* ---------- allocation ---------- */
Obj *alloc_obj(size_t size, OType type, bool perm) {
    Obj *o = xalloc(size);
    o->type = type;
    o->marked = false;
    o->perm = perm;
    if (perm) {
        o->next = NULL;
    } else {
        o->next = vm.objects;
        vm.objects = o;
        vm.bytes += size;
    }
    return o;
}

static ObjString *alloc_string(int len, bool perm) {
    ObjString *s = (ObjString *)alloc_obj(sizeof(ObjString) + (size_t)len + 1, O_STR, perm);
    s->len = len;
    s->chars[len] = '\0';
    return s;
}

ObjString *new_string(const char *chars, int len) {
    ObjString *s = alloc_string(len, false);
    memcpy(s->chars, chars, (size_t)len);
    return s;
}

static uint32_t hash_str(const char *c, int len) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < len; i++) { h ^= (uint8_t)c[i]; h *= 16777619u; }
    return h;
}

static void intern_grow(void) {
    int ncap = vm.cintern ? vm.cintern * 2 : 64;
    ObjString **tab = xalloc((size_t)ncap * sizeof *tab);
    for (int i = 0; i < ncap; i++) tab[i] = NULL;
    for (int i = 0; i < vm.cintern; i++) {
        ObjString *s = vm.interned[i];
        if (!s) continue;
        uint32_t idx = hash_str(s->chars, s->len) % (uint32_t)ncap;
        while (tab[idx]) idx = (idx + 1) % (uint32_t)ncap;
        tab[idx] = s;
    }
    free(vm.interned);
    vm.interned = tab;
    vm.cintern = ncap;
}

/* Interned strings are permanent: identifiers can be compared by pointer. */
ObjString *intern(const char *chars, int len) {
    if ((vm.nintern + 1) * 10 >= vm.cintern * 7) intern_grow();
    uint32_t idx = hash_str(chars, len) % (uint32_t)vm.cintern;
    while (vm.interned[idx]) {
        ObjString *s = vm.interned[idx];
        if (s->len == len && memcmp(s->chars, chars, (size_t)len) == 0) return s;
        idx = (idx + 1) % (uint32_t)vm.cintern;
    }
    ObjString *s = alloc_string(len, true);
    memcpy(s->chars, chars, (size_t)len);
    vm.interned[idx] = s;
    vm.nintern++;
    return s;
}

ObjList *new_list(int cap) {
    ObjList *l = (ObjList *)alloc_obj(sizeof(ObjList), O_LIST, false);
    l->len = 0;
    l->cap = cap;
    l->items = cap ? xalloc((size_t)cap * sizeof(Value)) : NULL;
    vm.bytes += (size_t)cap * sizeof(Value);
    return l;
}

void list_push(ObjList *l, Value v) {
    if (l->len == l->cap) {
        int ncap = l->cap ? l->cap * 2 : 8;
        l->items = xrealloc(l->items, (size_t)ncap * sizeof(Value));
        vm.bytes += (size_t)(ncap - l->cap) * sizeof(Value);
        l->cap = ncap;
    }
    l->items[l->len++] = v;
}

ObjEnv *new_env(ObjEnv *parent) {
    ObjEnv *e = (ObjEnv *)alloc_obj(sizeof(ObjEnv), O_ENV, false);
    e->parent = parent;
    e->n = e->cap = 0;
    e->names = NULL;
    e->vals = NULL;
    return e;
}

void env_define(ObjEnv *e, ObjString *name, Value v) {
    for (int i = 0; i < e->n; i++)
        if (e->names[i] == name) { e->vals[i] = v; return; }
    if (e->n == e->cap) {
        int ncap = e->cap ? e->cap * 2 : 4;
        e->names = xrealloc(e->names, (size_t)ncap * sizeof *e->names);
        e->vals = xrealloc(e->vals, (size_t)ncap * sizeof *e->vals);
        vm.bytes += (size_t)(ncap - e->cap) * (sizeof(Value) + sizeof(void *));
        e->cap = ncap;
    }
    e->names[e->n] = name;
    e->vals[e->n++] = v;
}

Value *env_find(ObjEnv *e, ObjString *name) {
    for (; e; e = e->parent)
        for (int i = 0; i < e->n; i++)
            if (e->names[i] == name) return &e->vals[i];
    return NULL;
}

ObjClosure *new_closure(ObjFunc *fn, ObjEnv *env) {
    ObjClosure *c = (ObjClosure *)alloc_obj(sizeof(ObjClosure), O_CLOSURE, false);
    c->fn = fn;
    c->env = env;
    return c;
}

/* ---------- value semantics ---------- */
bool truthy(Value v) { return !(v.t == V_NIL || (v.t == V_BOOL && !v.as.b)); }

bool values_equal(Value a, Value b) {
    if (a.t != b.t) return false;
    switch (a.t) {
    case V_NIL: return true;
    case V_BOOL: return a.as.b == b.as.b;
    case V_NUM: return a.as.n == b.as.n;
    case V_OBJ:
        if (a.as.o == b.as.o) return true;
        if (a.as.o->type != b.as.o->type) return false;
        if (a.as.o->type == O_STR) {
            ObjString *x = (ObjString *)a.as.o, *y = (ObjString *)b.as.o;
            return x->len == y->len && memcmp(x->chars, y->chars, (size_t)x->len) == 0;
        }
        if (a.as.o->type == O_LIST) {
            ObjList *x = (ObjList *)a.as.o, *y = (ObjList *)b.as.o;
            if (x->len != y->len) return false;
            for (int i = 0; i < x->len; i++)
                if (!values_equal(x->items[i], y->items[i])) return false;
            return true;
        }
        return false;
    }
    return false;
}

const char *type_name(Value v) {
    switch (v.t) {
    case V_NIL: return "nil";
    case V_BOOL: return "bool";
    case V_NUM: return "number";
    case V_OBJ:
        switch (v.as.o->type) {
        case O_STR: return "string";
        case O_LIST: return "list";
        default: return "function";
        }
    }
    return "?";
}

static void fmt_num(Buf *b, double n) {
    char tmp[64];
    int len;
    if (isnan(n)) len = snprintf(tmp, sizeof tmp, "nan");
    else if (isinf(n)) len = snprintf(tmp, sizeof tmp, n < 0 ? "-inf" : "inf");
    else if (n == 0) len = snprintf(tmp, sizeof tmp, "0");
    else if (n == floor(n) && fabs(n) < 1e15) len = snprintf(tmp, sizeof tmp, "%.0f", n);
    else len = snprintf(tmp, sizeof tmp, "%.14g", n);
    buf_add(b, tmp, len);
}

void show_value(Buf *b, Value v, bool quote, int depth) {
    switch (v.t) {
    case V_NIL: buf_add(b, "nil", 3); return;
    case V_BOOL: if (v.as.b) buf_add(b, "true", 4); else buf_add(b, "false", 5); return;
    case V_NUM: fmt_num(b, v.as.n); return;
    case V_OBJ: break;
    }
    switch (v.as.o->type) {
    case O_STR: {
        ObjString *s = (ObjString *)v.as.o;
        if (quote) buf_add(b, "\"", 1);
        buf_add(b, s->chars, s->len);
        if (quote) buf_add(b, "\"", 1);
        return;
    }
    case O_LIST: {
        ObjList *l = (ObjList *)v.as.o;
        if (depth > 8) { buf_add(b, "[...]", 5); return; }
        buf_add(b, "[", 1);
        for (int i = 0; i < l->len; i++) {
            if (i) buf_add(b, ", ", 2);
            show_value(b, l->items[i], true, depth + 1);
        }
        buf_add(b, "]", 1);
        return;
    }
    case O_FUNC: case O_CLOSURE: {
        ObjFunc *f = v.as.o->type == O_FUNC ? (ObjFunc *)v.as.o : ((ObjClosure *)v.as.o)->fn;
        buf_add(b, "<fn ", 4);
        buf_add(b, f->name, (int)strlen(f->name));
        buf_add(b, ">", 1);
        return;
    }
    case O_NATIVE: {
        ObjNative *n = (ObjNative *)v.as.o;
        buf_add(b, "<native ", 8);
        buf_add(b, n->name, (int)strlen(n->name));
        buf_add(b, ">", 1);
        return;
    }
    case O_ENV: buf_add(b, "<env>", 5); return;
    }
}

/* ---------- garbage collector (stop-the-world mark & sweep) ----------
 * Collections only start at "safe points" in the VM (calls and backward jumps),
 * never inside an allocation, so C code holding fresh objects in locals is safe
 * as long as it keeps them reachable (natives root temporaries on the VM stack). */
static Obj **gray;
static int ngray, cgray;

static void mark_obj(Obj *o) {
    if (!o || o->perm || o->marked) return;
    o->marked = true;
    if (ngray == cgray) {
        cgray = cgray ? cgray * 2 : 256;
        gray = xrealloc(gray, (size_t)cgray * sizeof *gray);
    }
    gray[ngray++] = o;
}

static void mark_val(Value v) { if (v.t == V_OBJ) mark_obj(v.as.o); }

static void blacken(Obj *o) {
    switch (o->type) {
    case O_LIST: {
        ObjList *l = (ObjList *)o;
        for (int i = 0; i < l->len; i++) mark_val(l->items[i]);
        break;
    }
    case O_CLOSURE: mark_obj((Obj *)((ObjClosure *)o)->env); break;
    case O_ENV: {
        ObjEnv *e = (ObjEnv *)o;
        mark_obj((Obj *)e->parent);
        for (int i = 0; i < e->n; i++) mark_val(e->vals[i]);
        break;
    }
    default: break;
    }
}

static size_t obj_size(Obj *o) {
    switch (o->type) {
    case O_STR: return sizeof(ObjString) + (size_t)((ObjString *)o)->len + 1;
    case O_LIST: return sizeof(ObjList) + (size_t)((ObjList *)o)->cap * sizeof(Value);
    case O_ENV: return sizeof(ObjEnv) + (size_t)((ObjEnv *)o)->cap * (sizeof(Value) + sizeof(void *));
    case O_CLOSURE: return sizeof(ObjClosure);
    default: return sizeof(ObjNative);
    }
}

static void free_obj(Obj *o) {
    if (o->type == O_LIST) free(((ObjList *)o)->items);
    else if (o->type == O_ENV) { free(((ObjEnv *)o)->names); free(((ObjEnv *)o)->vals); }
    free(o);
}

void collect_garbage(void) {
    for (Value *s = vm.stack; s < vm.top; s++) mark_val(*s);
    for (int i = 0; i < vm.nframes; i++) mark_obj((Obj *)vm.frames[i].env);
    mark_obj((Obj *)vm.globals);
    mark_val(vm.last);
    while (ngray) blacken(gray[--ngray]);

    size_t live = 0;
    Obj **p = &vm.objects;
    while (*p) {
        if ((*p)->marked) {
            (*p)->marked = false;
            live += obj_size(*p);
            p = &(*p)->next;
        } else {
            Obj *dead = *p;
            *p = dead->next;
            free_obj(dead);
        }
    }
    vm.bytes = live;
    vm.next_gc = live * 2 < (1u << 20) ? (1u << 20) : live * 2;
}

void maybe_gc(void) {
    if (vm.gc_stress || vm.bytes > vm.next_gc) collect_garbage();
}
