/* Loom - shared declarations for the native implementation. */
#ifndef LOOM_H
#define LOOM_H

#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LOOM_VERSION "0.3.0"

/* ---------- values ---------- */
typedef struct Obj Obj;
typedef enum { V_NIL, V_BOOL, V_NUM, V_OBJ } VType;
typedef struct {
    VType t;
    union { bool b; double n; Obj *o; } as;
} Value;

#define NIL_V      ((Value){V_NIL, {.b = false}})
#define BOOL_V(x)  ((Value){V_BOOL, {.b = (x)}})
#define NUM_V(x)   ((Value){V_NUM, {.n = (x)}})
#define OBJ_V(x)   ((Value){V_OBJ, {.o = (Obj *)(x)}})

typedef enum { O_STR, O_LIST, O_MAP, O_MESH, O_FUNC, O_CLOSURE, O_NATIVE, O_ENV } OType;
struct Obj { OType type; bool marked; bool perm; Obj *next; };

#define IS_OBJ(v, ty) ((v).t == V_OBJ && (v).as.o->type == (ty))

typedef struct { Obj o; int len; char chars[]; } ObjString;
typedef struct { Obj o; int len, cap; Value *items; } ObjList;
/* insertion-ordered hash map: dense key/value arrays plus an open-addressing index */
typedef struct { Obj o; int len, cap; Value *keys, *vals; int *index; int icap; } ObjMap;
/* triangle mesh for the 3D renderer */
typedef struct { Obj o; int nv, nt; double *pos, *nrm, *uv; int *idx; } ObjMesh;

/* ---------- bytecode ---------- */
#define OPCODES(X) \
    X(CONST) X(LOAD) X(DEFINE) X(STORE) X(POP) X(DUP) \
    X(ADD) X(SUB) X(MUL) X(DIV) X(MOD) \
    X(LT) X(LE) X(GT) X(GE) X(EQ) X(NE) X(NEG) X(NOT) \
    X(JMP) X(JMPF) X(JMPF_KEEP) X(JMPT_KEEP) \
    X(LIST) X(MAP) X(INDEX) X(SETINDEX) X(DUP2) X(LEN) X(ITER) \
    X(MAKEFN) X(ENTER) X(EXIT) X(CALL) X(RET)

enum {
#define X(n) OP_##n,
    OPCODES(X)
#undef X
    OP_COUNT
};

typedef struct { uint8_t op; int arg; int line; } Instr;

typedef struct {
    Obj o;
    const char *name;
    int arity;
    ObjString **params;
    Instr *code;
    int ncode, ccode;
    Value *consts;
    int nconst, cconst;
} ObjFunc;

typedef struct ObjEnv ObjEnv;
struct ObjEnv { Obj o; ObjEnv *parent; int n, cap; ObjString **names; Value *vals; };

typedef struct { Obj o; ObjFunc *fn; ObjEnv *env; } ObjClosure;

typedef Value (*NativeFn)(int argc, Value *argv);
typedef struct { Obj o; const char *name; int min, max; NativeFn fn; } ObjNative;

/* ---------- lexer ---------- */
typedef enum {
    T_EOF, T_NUM, T_STR, T_ID,
    T_LPAREN, T_RPAREN, T_LBRACE, T_RBRACE, T_LBRACK, T_RBRACK, T_COMMA, T_SEMI,
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PERCENT,
    T_EQ, T_EQEQ, T_NEQ, T_LT, T_LE, T_GT, T_GE,
    T_PLUSEQ, T_MINUSEQ, T_STAREQ, T_SLASHEQ, T_DOT, T_COLON,
    T_LET, T_FN, T_IF, T_ELSE, T_WHILE, T_FOR, T_IN, T_RETURN, T_BREAK, T_CONTINUE,
    T_TRUE, T_FALSE, T_NIL, T_AND, T_OR, T_NOT
} TokType;

typedef struct { TokType type; const char *start; int len; int line; double num; } Token;
typedef struct { const char *cur; int line; } Lexer;

void lex_init(Lexer *L, const char *src);
Token lex_next(Lexer *L);

/* ---------- virtual machine ---------- */
typedef struct { ObjFunc *fn; int ip; ObjEnv *env; } Frame;

#define FRAMES_MAX 10000
#define STACK_MAX 65536

typedef struct {
    Value stack[STACK_MAX];
    Value *top;
    Frame frames[FRAMES_MAX];
    int nframes;
    ObjEnv *globals;
    Value last;                 /* value of the last expression statement (REPL) */
    Obj *objects;               /* every collectable object */
    size_t bytes, next_gc;
    bool gc_stress;
    int cur_line;
    jmp_buf jb;
    char err[512];
    ObjString **interned;       /* intern table for identifiers / literals */
    int nintern, cintern;
} VM;

extern VM vm;

/* growable text buffer */
typedef struct { char *d; int len, cap; } Buf;
void buf_add(Buf *b, const char *s, int n);
void buf_free(Buf *b);

/* errors: formats a message into vm.err and longjmps to the nearest vm_run */
void loom_error(int line, const char *fmt, ...) __attribute__((noreturn, format(printf, 2, 3)));

/* objects (object.c) */
Obj *alloc_obj(size_t size, OType type, bool perm);
ObjString *new_string(const char *chars, int len);
ObjString *intern(const char *chars, int len);
ObjList *new_list(int cap);
void list_push(ObjList *l, Value v);
ObjMap *new_map(void);
Value map_get(ObjMap *m, Value key, bool *found);
void map_set(ObjMap *m, Value key, Value v);
bool map_delete(ObjMap *m, Value key);
ObjMesh *new_mesh(int nv, int nt);
ObjEnv *new_env(ObjEnv *parent);
void env_define(ObjEnv *e, ObjString *name, Value v);
Value *env_find(ObjEnv *e, ObjString *name);
ObjClosure *new_closure(ObjFunc *fn, ObjEnv *env);
bool truthy(Value v);
bool values_equal(Value a, Value b);
const char *type_name(Value v);
void show_value(Buf *b, Value v, bool quote, int depth);
void collect_garbage(void);
void maybe_gc(void);

/* compiler (compiler.c) */
ObjFunc *compile(const char *src);
void disassemble(ObjFunc *f);

/* vm (vm.c) */
void vm_init(void);
bool vm_run(const char *src, bool dump_only);
Value vm_call(Value fn, int argc, Value *argv);
void install_builtins(void);
void install_math_builtins(void);
void load_prelude(void);
void loom_seed(uint64_t s);

#endif
