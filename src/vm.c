/* The bytecode interpreter loop. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "loom.h"

void vm_init(void) {
    memset(&vm, 0, sizeof vm);
    vm.top = vm.stack;
    vm.next_gc = 1u << 20;
    vm.gc_stress = getenv("LOOM_GC_STRESS") != NULL;
    vm.globals = new_env(NULL);
    install_builtins();
    load_prelude();
}

static inline void push(Value v) {
    if (vm.top >= vm.stack + STACK_MAX) loom_error(0, "stack overflow");
    *vm.top++ = v;
}

static void need_numbers(const char *op, Value a, Value b) {
    if (a.t != V_NUM || b.t != V_NUM)
        loom_error(0, "operator '%s' cannot be applied to %s and %s", op, type_name(a), type_name(b));
}

static int str_cmp(ObjString *a, ObjString *b) {
    int n = a->len < b->len ? a->len : b->len;
    int c = memcmp(a->chars, b->chars, (size_t)n);
    return c ? c : a->len - b->len;
}

static Value arith(int op, Value a, Value b) {
    switch (op) {
    case OP_EQ: return BOOL_V(values_equal(a, b));
    case OP_NE: return BOOL_V(!values_equal(a, b));
    case OP_ADD:
        if (a.t == V_NUM && b.t == V_NUM) return NUM_V(a.as.n + b.as.n);
        if (IS_OBJ(a, O_STR) && IS_OBJ(b, O_STR)) {
            ObjString *x = (ObjString *)a.as.o, *y = (ObjString *)b.as.o;
            ObjString *s = new_string(x->chars, x->len + y->len);
            memcpy(s->chars, x->chars, (size_t)x->len);
            memcpy(s->chars + x->len, y->chars, (size_t)y->len);
            return OBJ_V(s);
        }
        if (IS_OBJ(a, O_LIST) && IS_OBJ(b, O_LIST)) {
            ObjList *x = (ObjList *)a.as.o, *y = (ObjList *)b.as.o;
            ObjList *l = new_list(x->len + y->len);
            for (int i = 0; i < x->len; i++) l->items[l->len++] = x->items[i];
            for (int i = 0; i < y->len; i++) l->items[l->len++] = y->items[i];
            return OBJ_V(l);
        }
        if (IS_OBJ(a, O_STR) || IS_OBJ(b, O_STR))
            loom_error(0, "cannot add %s and %s (use str())", type_name(a), type_name(b));
        need_numbers("+", a, b);
        break;
    case OP_LT: case OP_LE: case OP_GT: case OP_GE:
        if (IS_OBJ(a, O_STR) && IS_OBJ(b, O_STR)) {
            int c = str_cmp((ObjString *)a.as.o, (ObjString *)b.as.o);
            return BOOL_V(op == OP_LT ? c < 0 : op == OP_LE ? c <= 0 : op == OP_GT ? c > 0 : c >= 0);
        }
        need_numbers(op == OP_LT ? "<" : op == OP_LE ? "<=" : op == OP_GT ? ">" : ">=", a, b);
        return BOOL_V(op == OP_LT ? a.as.n < b.as.n : op == OP_LE ? a.as.n <= b.as.n
                      : op == OP_GT ? a.as.n > b.as.n : a.as.n >= b.as.n);
    case OP_SUB: need_numbers("-", a, b); return NUM_V(a.as.n - b.as.n);
    case OP_MUL: need_numbers("*", a, b); return NUM_V(a.as.n * b.as.n);
    case OP_DIV:
        need_numbers("/", a, b);
        if (b.as.n == 0) loom_error(0, "division by zero");
        return NUM_V(a.as.n / b.as.n);
    case OP_MOD:
        need_numbers("%", a, b);
        if (b.as.n == 0) loom_error(0, "division by zero");
        return NUM_V(fmod(a.as.n, b.as.n));
    }
    return NUM_V(a.as.n + b.as.n);
}

static int index_of(Value container, int len, Value idx) {
    (void)container;
    if (idx.t != V_NUM || idx.as.n != floor(idx.as.n)) loom_error(0, "index must be an integer");
    double d = idx.as.n;
    if (d < -len || d >= len) loom_error(0, "index %.0f out of range (length %d)", d, len);
    return (int)(d < 0 ? d + len : d);
}

static void enter_closure(ObjClosure *c, int argc, Value *args) {
    ObjFunc *fn = c->fn;
    if (argc != fn->arity)
        loom_error(0, "%s() takes %d argument(s), got %d", fn->name, fn->arity, argc);
    if (vm.nframes >= FRAMES_MAX) loom_error(0, "stack overflow");
    ObjEnv *env = new_env(c->env);
    for (int i = 0; i < argc; i++) env_define(env, fn->params[i], args[i]);
    vm.frames[vm.nframes++] = (Frame){fn, 0, env};
}

static Value call_native(ObjNative *n, int argc, Value *argv) {
    if (argc < n->min || (n->max >= 0 && argc > n->max)) {
        if (n->min == n->max) loom_error(0, "%s() takes %d argument(s), got %d", n->name, n->min, argc);
        loom_error(0, "%s() got %d argument(s), expected %d%s", n->name, argc, n->min,
                   n->max < 0 ? " or more" : n->max == n->min + 1 ? " or one more" : " to more");
    }
    return n->fn(argc, argv);
}

static Value run(int base) {
    for (;;) {
        Frame *f = &vm.frames[vm.nframes - 1];
        Instr in = f->fn->code[f->ip++];
        vm.cur_line = in.line;
        switch (in.op) {
        case OP_CONST: push(f->fn->consts[in.arg]); break;
        case OP_LOAD: {
            ObjString *name = (ObjString *)f->fn->consts[in.arg].as.o;
            Value *slot = env_find(f->env, name);
            if (!slot) loom_error(0, "undefined variable '%s'", name->chars);
            push(*slot);
            break;
        }
        case OP_DEFINE: {
            ObjString *name = (ObjString *)f->fn->consts[in.arg].as.o;
            env_define(f->env, name, *--vm.top);
            break;
        }
        case OP_STORE: {
            ObjString *name = (ObjString *)f->fn->consts[in.arg].as.o;
            Value *slot = env_find(f->env, name);
            if (!slot) loom_error(0, "assignment to undefined variable '%s'", name->chars);
            *slot = *--vm.top;
            break;
        }
        case OP_POP: vm.last = *--vm.top; break;
        case OP_DUP: push(vm.top[-1]); break;
        case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
        case OP_LT: case OP_LE: case OP_GT: case OP_GE: case OP_EQ: case OP_NE: {
            Value b = vm.top[-1], a = vm.top[-2];
            Value r = arith(in.op, a, b);
            vm.top--;
            vm.top[-1] = r;
            break;
        }
        case OP_NEG: {
            Value v = vm.top[-1];
            if (v.t != V_NUM) loom_error(0, "operator '-' cannot be applied to %s", type_name(v));
            vm.top[-1] = NUM_V(-v.as.n);
            break;
        }
        case OP_NOT: vm.top[-1] = BOOL_V(!truthy(vm.top[-1])); break;
        case OP_JMP:
            if (in.arg < f->ip) maybe_gc();      /* backward jump: safe point */
            f->ip = in.arg;
            break;
        case OP_JMPF: if (!truthy(*--vm.top)) f->ip = in.arg; break;
        case OP_JMPF_KEEP: if (truthy(vm.top[-1])) vm.top--; else f->ip = in.arg; break;
        case OP_JMPT_KEEP: if (truthy(vm.top[-1])) f->ip = in.arg; else vm.top--; break;
        case OP_LIST: {
            ObjList *l = new_list(in.arg);
            if (in.arg) memcpy(l->items, vm.top - in.arg, (size_t)in.arg * sizeof(Value));
            l->len = in.arg;
            vm.top -= in.arg;
            push(OBJ_V(l));
            break;
        }
        case OP_MAP: {
            ObjMap *m = new_map();
            Value *kv = vm.top - in.arg * 2;
            push(OBJ_V(m));                       /* keep reachable while filling */
            for (int i = 0; i < in.arg; i++) map_set(m, kv[2 * i], kv[2 * i + 1]);
            vm.top--;
            vm.top -= in.arg * 2;
            push(OBJ_V(m));
            break;
        }
        case OP_DUP2: {
            Value a = vm.top[-2], b = vm.top[-1];
            push(a);
            push(b);
            break;
        }
        case OP_LEN: {
            Value v = vm.top[-1];
            if (IS_OBJ(v, O_LIST)) vm.top[-1] = NUM_V(((ObjList *)v.as.o)->len);
            else if (IS_OBJ(v, O_STR)) vm.top[-1] = NUM_V(((ObjString *)v.as.o)->len);
            else if (IS_OBJ(v, O_MAP)) vm.top[-1] = NUM_V(((ObjMap *)v.as.o)->len);
            else loom_error(0, "cannot take the length of %s", type_name(v));
            break;
        }
        case OP_ITER: {                           /* normalise an iterable into a list */
            Value v = vm.top[-1];
            if (IS_OBJ(v, O_LIST)) break;
            if (IS_OBJ(v, O_MAP)) {
                ObjMap *m = (ObjMap *)v.as.o;
                ObjList *l = new_list(m->len);
                for (int i = 0; i < m->len; i++) l->items[l->len++] = m->keys[i];
                vm.top[-1] = OBJ_V(l);
            } else if (IS_OBJ(v, O_STR)) {
                ObjString *s = (ObjString *)v.as.o;
                ObjList *l = new_list(s->len);
                for (int i = 0; i < s->len; i++) l->items[l->len++] = OBJ_V(new_string(s->chars + i, 1));
                vm.top[-1] = OBJ_V(l);
            } else {
                loom_error(0, "cannot iterate over %s", type_name(v));
            }
            break;
        }
        case OP_INDEX: {
            Value idx = vm.top[-1], obj = vm.top[-2];
            Value r;
            if (IS_OBJ(obj, O_MAP)) {
                bool found;
                r = map_get((ObjMap *)obj.as.o, idx, &found);
            } else if (IS_OBJ(obj, O_LIST)) {
                ObjList *l = (ObjList *)obj.as.o;
                r = l->items[index_of(obj, l->len, idx)];
            } else if (IS_OBJ(obj, O_STR)) {
                ObjString *s = (ObjString *)obj.as.o;
                r = OBJ_V(new_string(s->chars + index_of(obj, s->len, idx), 1));
            } else {
                loom_error(0, "cannot index %s", type_name(obj));
            }
            vm.top--;
            vm.top[-1] = r;
            break;
        }
        case OP_SETINDEX: {
            Value v = vm.top[-1], idx = vm.top[-2], obj = vm.top[-3];
            if (IS_OBJ(obj, O_MAP)) {
                map_set((ObjMap *)obj.as.o, idx, v);
                vm.top -= 2;
                vm.top[-1] = v;
                break;
            }
            if (!IS_OBJ(obj, O_LIST)) loom_error(0, "only lists and maps support index assignment, not %s", type_name(obj));
            ObjList *l = (ObjList *)obj.as.o;
            l->items[index_of(obj, l->len, idx)] = v;
            vm.top -= 2;
            vm.top[-1] = v;
            break;
        }
        case OP_MAKEFN: push(OBJ_V(new_closure((ObjFunc *)f->fn->consts[in.arg].as.o, f->env))); break;
        case OP_ENTER: f->env = new_env(f->env); break;
        case OP_EXIT: f->env = f->env->parent; break;
        case OP_CALL: {
            int argc = in.arg;
            Value callee = vm.top[-argc - 1];
            if (IS_OBJ(callee, O_CLOSURE)) {
                maybe_gc();                      /* call: safe point (args are on the stack) */
                enter_closure((ObjClosure *)callee.as.o, argc, vm.top - argc);
                vm.top -= argc + 1;
            } else if (IS_OBJ(callee, O_NATIVE)) {
                Value r = call_native((ObjNative *)callee.as.o, argc, vm.top - argc);
                vm.top -= argc + 1;
                push(r);
            } else {
                Buf b = {0};
                show_value(&b, callee, true, 0);
                loom_error(0, "%s is not callable", b.d);
            }
            break;
        }
        case OP_RET: {
            Value v = *--vm.top;
            vm.nframes--;
            if (vm.nframes == base) return v;
            push(v);
            break;
        }
        }
    }
}

/* Calls any Loom value from C. argv must stay reachable (e.g. live on the VM stack). */
Value vm_call(Value fn, int argc, Value *argv) {
    if (IS_OBJ(fn, O_NATIVE)) return call_native((ObjNative *)fn.as.o, argc, argv);
    if (!IS_OBJ(fn, O_CLOSURE)) loom_error(0, "%s is not callable", type_name(fn));
    for (int i = 0; i < argc; i++) push(argv[i]);
    int base = vm.nframes;
    enter_closure((ObjClosure *)fn.as.o, argc, vm.top - argc);
    vm.top -= argc;
    return run(base);
}

bool vm_run(const char *src, bool dump_only) {
    vm.top = vm.stack;
    vm.nframes = 0;
    vm.cur_line = 0;
    if (setjmp(vm.jb)) {
        vm.top = vm.stack;
        vm.nframes = 0;
        return false;
    }
    ObjFunc *main_fn = compile(src);
    if (dump_only) { disassemble(main_fn); return true; }
    vm.last = NIL_V;
    vm.frames[0] = (Frame){main_fn, 0, vm.globals};
    vm.nframes = 1;
    run(0);
    return true;
}
