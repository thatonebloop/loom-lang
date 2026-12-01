/* Single-pass compiler: recursive descent + precedence climbing that emits
 * bytecode directly (no AST). Also contains the disassembler. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "loom.h"

typedef struct Loop {
    int depth, start;
    int *breaks;
    int nbreaks, cbreaks;
    struct Loop *outer;
} Loop;

typedef struct Comp {
    ObjFunc *fn;
    Loop *loop;
    int depth;          /* block-scope nesting inside the current function */
} Comp;

static struct { Token cur, next; Lexer lex; } P;
static Comp *C;
static int lv_end;      /* code length right after the last assignable expression */

/* ---------- token helpers ---------- */
static void advance(void) { P.cur = P.next; P.next = lex_next(&P.lex); }
static bool check(TokType t) { return P.cur.type == t; }
static bool match(TokType t) { if (check(t)) { advance(); return true; } return false; }

static void unexpected(Token t) {
    if (t.type == T_EOF) loom_error(t.line, "unexpected end of input");
    loom_error(t.line, "unexpected '%.*s'", t.len, t.start);
}

static void expect(TokType t, const char *what) {
    if (match(t)) return;
    if (P.cur.type == T_EOF) loom_error(P.cur.line, "expected %s but reached end of input", what);
    loom_error(P.cur.line, "expected %s but found '%.*s'", what, P.cur.len, P.cur.start);
}

/* ---------- emitting ---------- */
static ObjFunc *new_func(const char *name) {
    ObjFunc *f = (ObjFunc *)alloc_obj(sizeof(ObjFunc), O_FUNC, true);
    f->name = strdup(name);
    f->arity = 0;
    f->params = NULL;
    f->code = NULL;
    f->ncode = f->ccode = 0;
    f->consts = NULL;
    f->nconst = f->cconst = 0;
    return f;
}

static int emit(int op, int arg, int line) {
    ObjFunc *f = C->fn;
    if (f->ncode == f->ccode) {
        f->ccode = f->ccode ? f->ccode * 2 : 32;
        f->code = realloc(f->code, (size_t)f->ccode * sizeof(Instr));
    }
    f->code[f->ncode] = (Instr){(uint8_t)op, arg, line};
    return f->ncode++;
}

static int add_const(Value v) {
    ObjFunc *f = C->fn;
    for (int i = 0; i < f->nconst; i++) {
        Value c = f->consts[i];
        if (c.t != v.t) continue;
        if (v.t == V_NIL) return i;
        if (v.t == V_BOOL && c.as.b == v.as.b) return i;
        if (v.t == V_NUM && c.as.n == v.as.n) return i;
        if (v.t == V_OBJ && c.as.o == v.as.o) return i;
    }
    if (f->nconst == f->cconst) {
        f->cconst = f->cconst ? f->cconst * 2 : 16;
        f->consts = realloc(f->consts, (size_t)f->cconst * sizeof(Value));
    }
    f->consts[f->nconst] = v;
    return f->nconst++;
}

static int name_const(Token t) { return add_const(OBJ_V(intern(t.start, t.len))); }

static void patch(int at) {
    C->fn->code[at].arg = C->fn->ncode;
    lv_end = -1;
}

/* ---------- expressions ---------- */
static void expr(void);
static void statement(void);
static ObjFunc *function(const char *name);

static void string_literal(Token t) {
    char *buf = malloc((size_t)t.len);
    int n = 0;
    for (int i = 1; i < t.len - 1; i++) {
        char c = t.start[i];
        if (c == '\\' && i + 1 < t.len - 1) {
            c = t.start[++i];
            switch (c) { case 'n': c = '\n'; break; case 't': c = '\t'; break; case 'r': c = '\r'; break; case '0': c = '\0'; break; default: break; }
        }
        buf[n++] = c;
    }
    emit(OP_CONST, add_const(OBJ_V(intern(buf, n))), t.line);
    free(buf);
}

static void primary(void) {
    Token t = P.cur;
    advance();
    switch (t.type) {
    case T_NUM: emit(OP_CONST, add_const(NUM_V(t.num)), t.line); break;
    case T_STR: string_literal(t); break;
    case T_TRUE: emit(OP_CONST, add_const(BOOL_V(true)), t.line); break;
    case T_FALSE: emit(OP_CONST, add_const(BOOL_V(false)), t.line); break;
    case T_NIL: emit(OP_CONST, add_const(NIL_V), t.line); break;
    case T_ID:
        emit(OP_LOAD, name_const(t), t.line);
        lv_end = C->fn->ncode;
        break;
    case T_LPAREN:
        expr();
        expect(T_RPAREN, "')'");
        break;
    case T_LBRACK: {
        int n = 0;
        if (!check(T_RBRACK)) {
            do {
                if (check(T_RBRACK)) break;
                expr();
                n++;
            } while (match(T_COMMA));
        }
        expect(T_RBRACK, "']'");
        emit(OP_LIST, n, t.line);
        break;
    }
    case T_FN: {
        ObjFunc *f = function("<lambda>");
        emit(OP_MAKEFN, add_const(OBJ_V(f)), t.line);
        break;
    }
    default: unexpected(t);
    }
}

static void postfix(void) {
    primary();
    for (;;) {
        int line = P.cur.line;
        if (match(T_LPAREN)) {
            int n = 0;
            if (!check(T_RPAREN)) {
                do {
                    if (check(T_RPAREN)) break;
                    expr();
                    n++;
                } while (match(T_COMMA));
            }
            expect(T_RPAREN, "')'");
            emit(OP_CALL, n, line);
        } else if (match(T_LBRACK)) {
            expr();
            expect(T_RBRACK, "']'");
            emit(OP_INDEX, 0, line);
            lv_end = C->fn->ncode;
        } else {
            return;
        }
    }
}

static void unary(void) {
    if (check(T_MINUS) || check(T_NOT)) {
        Token t = P.cur;
        advance();
        unary();
        emit(t.type == T_MINUS ? OP_NEG : OP_NOT, 0, t.line);
        return;
    }
    postfix();
}

static int prec_of(TokType t) {
    switch (t) {
    case T_OR: return 1;
    case T_AND: return 2;
    case T_EQEQ: case T_NEQ: return 3;
    case T_LT: case T_LE: case T_GT: case T_GE: return 4;
    case T_PLUS: case T_MINUS: return 5;
    case T_STAR: case T_SLASH: case T_PERCENT: return 6;
    default: return 0;
    }
}

static int op_of(TokType t) {
    switch (t) {
    case T_PLUS: return OP_ADD;   case T_MINUS: return OP_SUB;
    case T_STAR: return OP_MUL;   case T_SLASH: return OP_DIV;
    case T_PERCENT: return OP_MOD;
    case T_LT: return OP_LT;      case T_LE: return OP_LE;
    case T_GT: return OP_GT;      case T_GE: return OP_GE;
    case T_EQEQ: return OP_EQ;    default: return OP_NE;
    }
}

static void binary(int min_prec) {
    unary();
    for (;;) {
        Token t = P.cur;
        int p = prec_of(t.type);
        if (p == 0 || p <= min_prec) return;
        advance();
        if (t.type == T_AND || t.type == T_OR) {
            int j = emit(t.type == T_AND ? OP_JMPF_KEEP : OP_JMPT_KEEP, 0, t.line);
            binary(p);
            patch(j);
        } else {
            binary(p);
            emit(op_of(t.type), 0, t.line);
        }
    }
}

static void expr(void) {
    binary(0);
    if (!check(T_EQ)) return;
    int line = P.cur.line;
    advance();
    ObjFunc *f = C->fn;
    Instr last = f->ncode ? f->code[f->ncode - 1] : (Instr){0, 0, 0};
    if (lv_end == f->ncode && last.op == OP_LOAD) {
        f->ncode--;                       /* drop the load: we are storing instead */
        expr();
        emit(OP_DUP, 0, line);
        emit(OP_STORE, last.arg, line);
    } else if (lv_end == f->ncode && last.op == OP_INDEX) {
        f->ncode--;
        expr();
        emit(OP_SETINDEX, 0, line);
    } else {
        loom_error(line, "invalid assignment target");
    }
}

/* ---------- statements ---------- */
static void block(void) {
    int line = P.cur.line;
    expect(T_LBRACE, "'{'");
    emit(OP_ENTER, 0, line);
    C->depth++;
    while (!check(T_RBRACE)) {
        if (check(T_EOF)) loom_error(line, "unterminated block");
        statement();
    }
    advance();
    C->depth--;
    emit(OP_EXIT, 0, P.cur.line);
}

static void if_stmt(void) {
    int line = P.cur.line;
    advance();
    expr();
    int jf = emit(OP_JMPF, 0, line);
    block();
    if (match(T_ELSE)) {
        int jend = emit(OP_JMP, 0, line);
        patch(jf);
        if (check(T_IF)) if_stmt(); else block();
        patch(jend);
    } else {
        patch(jf);
    }
}

static void while_stmt(void) {
    int line = P.cur.line;
    advance();
    Loop loop = {C->depth, C->fn->ncode, NULL, 0, 0, C->loop};
    C->loop = &loop;
    expr();
    int jf = emit(OP_JMPF, 0, line);
    block();
    emit(OP_JMP, loop.start, line);
    patch(jf);
    for (int i = 0; i < loop.nbreaks; i++) patch(loop.breaks[i]);
    free(loop.breaks);
    C->loop = loop.outer;
}

static void loop_jump(bool is_break) {
    Token t = P.cur;
    advance();
    expect(T_SEMI, "';'");
    if (!C->loop) loom_error(t.line, "'%s' outside of a loop", is_break ? "break" : "continue");
    Loop *loop = C->loop;
    for (int i = C->depth - loop->depth; i > 0; i--) emit(OP_EXIT, 0, t.line);
    if (!is_break) { emit(OP_JMP, loop->start, t.line); return; }
    if (loop->nbreaks == loop->cbreaks) {
        loop->cbreaks = loop->cbreaks ? loop->cbreaks * 2 : 4;
        loop->breaks = realloc(loop->breaks, (size_t)loop->cbreaks * sizeof(int));
    }
    loop->breaks[loop->nbreaks++] = emit(OP_JMP, 0, t.line);
}

static void statement(void) {
    Token t = P.cur;
    switch (t.type) {
    case T_LET: {
        advance();
        Token name = P.cur;
        expect(T_ID, "a variable name");
        expect(T_EQ, "'='");
        expr();
        expect(T_SEMI, "';'");
        emit(OP_DEFINE, name_const(name), t.line);
        return;
    }
    case T_FN:
        if (P.next.type == T_ID) {
            advance();
            Token name = P.cur;
            advance();
            char *nm = strndup(name.start, (size_t)name.len);
            ObjFunc *f = function(nm);
            free(nm);
            emit(OP_MAKEFN, add_const(OBJ_V(f)), t.line);
            emit(OP_DEFINE, name_const(name), t.line);
            return;
        }
        break;
    case T_IF: if_stmt(); return;
    case T_WHILE: while_stmt(); return;
    case T_RETURN:
        advance();
        if (check(T_SEMI)) emit(OP_CONST, add_const(NIL_V), t.line);
        else expr();
        expect(T_SEMI, "';'");
        emit(OP_RET, 0, t.line);
        return;
    case T_BREAK: loop_jump(true); return;
    case T_CONTINUE: loop_jump(false); return;
    case T_LBRACE: block(); return;
    default: break;
    }
    expr();
    expect(T_SEMI, "';'");
    emit(OP_POP, 0, t.line);
}

/* Parses "(params) { body }" into a new function object. */
static ObjFunc *function(const char *name) {
    Comp comp = {new_func(name), NULL, 0};
    Comp *saved = C;
    C = &comp;
    int line = P.cur.line;
    expect(T_LPAREN, "'('");
    int cap = 0;
    while (!check(T_RPAREN)) {
        Token p = P.cur;
        expect(T_ID, "a parameter name");
        if (comp.fn->arity == cap) {
            cap = cap ? cap * 2 : 4;
            comp.fn->params = realloc(comp.fn->params, (size_t)cap * sizeof(ObjString *));
        }
        comp.fn->params[comp.fn->arity++] = intern(p.start, p.len);
        if (!match(T_COMMA)) break;
    }
    expect(T_RPAREN, "')'");
    expect(T_LBRACE, "'{'");
    while (!check(T_RBRACE)) {
        if (check(T_EOF)) loom_error(line, "unterminated function body");
        statement();
    }
    advance();
    emit(OP_CONST, add_const(NIL_V), line);
    emit(OP_RET, 0, line);
    C = saved;
    return comp.fn;
}

ObjFunc *compile(const char *src) {
    Comp comp = {new_func("<main>"), NULL, 0};
    C = &comp;
    lv_end = -1;
    lex_init(&P.lex, src);
    P.cur = lex_next(&P.lex);
    P.next = lex_next(&P.lex);
    while (!check(T_EOF)) statement();
    emit(OP_CONST, add_const(NIL_V), P.cur.line);
    emit(OP_RET, 0, P.cur.line);
    return comp.fn;
}

/* ---------- disassembler ---------- */
static const char *OP_NAMES[] = {
#define X(n) #n,
    OPCODES(X)
#undef X
};

static void dump(ObjFunc *f, int indent) {
    printf("%*s== %s(", indent, "", f->name);
    for (int i = 0; i < f->arity; i++) printf("%s%s", i ? ", " : "", f->params[i]->chars);
    printf(") ==\n");
    for (int i = 0; i < f->ncode; i++) {
        Instr in = f->code[i];
        printf("%*s%04d  L%-3d %-11s", indent, "", i, in.line, OP_NAMES[in.op]);
        switch (in.op) {
        case OP_CONST: case OP_LOAD: case OP_DEFINE: case OP_STORE: case OP_MAKEFN: {
            Buf b = {0};
            show_value(&b, f->consts[in.arg], true, 0);
            printf("%s", b.d ? b.d : "");
            buf_free(&b);
            break;
        }
        case OP_JMP: case OP_JMPF: case OP_JMPF_KEEP: case OP_JMPT_KEEP:
        case OP_LIST: case OP_CALL:
            printf("%d", in.arg);
            break;
        default: break;
        }
        printf("\n");
    }
    for (int i = 0; i < f->nconst; i++)
        if (IS_OBJ(f->consts[i], O_FUNC)) dump((ObjFunc *)f->consts[i].as.o, indent + 4);
}

void disassemble(ObjFunc *f) { dump(f, 0); }
