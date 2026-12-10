/* On-demand tokenizer. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "loom.h"

void lex_init(Lexer *L, const char *src) { L->cur = src; L->line = 1; }

static const struct { const char *word; TokType type; } KEYWORDS[] = {
    {"let", T_LET}, {"fn", T_FN}, {"if", T_IF}, {"else", T_ELSE},
    {"while", T_WHILE}, {"for", T_FOR}, {"in", T_IN}, {"return", T_RETURN}, {"break", T_BREAK},
    {"continue", T_CONTINUE}, {"true", T_TRUE}, {"false", T_FALSE},
    {"nil", T_NIL}, {"and", T_AND}, {"or", T_OR}, {"not", T_NOT},
};

static bool is_alpha(char c) { return isalpha((unsigned char)c) || c == '_'; }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }

Token lex_next(Lexer *L) {
    for (;;) {
        char c = *L->cur;
        if (c == ' ' || c == '\t' || c == '\r') L->cur++;
        else if (c == '\n') { L->line++; L->cur++; }
        else if (c == '#') { while (*L->cur && *L->cur != '\n') L->cur++; }
        else break;
    }

    Token t = {T_EOF, L->cur, 0, L->line, 0};
    char c = *L->cur;
    if (!c) return t;

    if (is_digit(c)) {
        const char *p = L->cur;
        if (c == '0' && (p[1] == 'x' || p[1] == 'X') && isxdigit((unsigned char)p[2])) {
            p += 2;                                  /* hex literal, e.g. 0xFF8800 */
            while (isxdigit((unsigned char)*p)) p++;
        } else {
            while (is_digit(*p)) p++;
            if (*p == '.' && is_digit(p[1])) { p++; while (is_digit(*p)) p++; }
        }
        char tmp[64];
        int n = (int)(p - L->cur);
        if (n >= (int)sizeof tmp) loom_error(L->line, "number literal too long");
        memcpy(tmp, L->cur, (size_t)n);
        tmp[n] = '\0';
        t.type = T_NUM;
        t.num = strtod(tmp, NULL);
        t.len = n;
        L->cur = p;
        return t;
    }

    if (c == '"') {
        const char *p = L->cur + 1;
        while (*p != '"') {
            if (*p == '\0' || *p == '\n') loom_error(L->line, "unterminated string");
            if (*p == '\\' && p[1] && p[1] != '\n') p++;
            p++;
        }
        p++;
        t.type = T_STR;
        t.len = (int)(p - L->cur);
        L->cur = p;
        return t;
    }

    if (is_alpha(c)) {
        const char *p = L->cur;
        while (is_alpha(*p) || is_digit(*p)) p++;
        t.len = (int)(p - L->cur);
        t.type = T_ID;
        for (size_t i = 0; i < sizeof KEYWORDS / sizeof *KEYWORDS; i++)
            if ((int)strlen(KEYWORDS[i].word) == t.len && !memcmp(KEYWORDS[i].word, L->cur, (size_t)t.len))
                t.type = KEYWORDS[i].type;
        L->cur = p;
        return t;
    }

    L->cur++;
    t.len = 1;
    char n = *L->cur;
    switch (c) {
    case '(': t.type = T_LPAREN; break;
    case ')': t.type = T_RPAREN; break;
    case '{': t.type = T_LBRACE; break;
    case '}': t.type = T_RBRACE; break;
    case '[': t.type = T_LBRACK; break;
    case ']': t.type = T_RBRACK; break;
    case ',': t.type = T_COMMA; break;
    case ';': t.type = T_SEMI; break;
    case '+': if (n == '=') { L->cur++; t.len = 2; t.type = T_PLUSEQ; } else t.type = T_PLUS; break;
    case '-': if (n == '=') { L->cur++; t.len = 2; t.type = T_MINUSEQ; } else t.type = T_MINUS; break;
    case '*': if (n == '=') { L->cur++; t.len = 2; t.type = T_STAREQ; } else t.type = T_STAR; break;
    case '/': if (n == '=') { L->cur++; t.len = 2; t.type = T_SLASHEQ; } else t.type = T_SLASH; break;
    case '.': t.type = T_DOT; break;
    case ':': t.type = T_COLON; break;
    case '%': t.type = T_PERCENT; break;
    case '=': if (n == '=') { L->cur++; t.len = 2; t.type = T_EQEQ; } else t.type = T_EQ; break;
    case '<': if (n == '=') { L->cur++; t.len = 2; t.type = T_LE; } else t.type = T_LT; break;
    case '>': if (n == '=') { L->cur++; t.len = 2; t.type = T_GE; } else t.type = T_GT; break;
    case '!':
        if (n == '=') { L->cur++; t.len = 2; t.type = T_NEQ; break; }
        /* fallthrough */
    default:
        loom_error(L->line, "unexpected character '%c'", c);
    }
    return t;
}
