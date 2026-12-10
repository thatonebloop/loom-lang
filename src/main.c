/* Command-line entry point: file runner, -e, --dis and a REPL. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#define HAVE_ISATTY 1
#endif

#include "loom.h"
#include "gfx.h"

static char *read_file(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) { fprintf(stderr, "loom: cannot open '%s'\n", path); return NULL; }
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    rewind(fp);
    char *buf = malloc((size_t)n + 1);
    size_t got = fread(buf, 1, (size_t)n, fp);
    buf[got] = '\0';
    fclose(fp);
    return buf;
}

static bool balanced(const char *s) {
    int depth = 0;
    bool in_str = false;
    for (; *s; s++) {
        if (in_str) { if (*s == '\\' && s[1]) s++; else if (*s == '"') in_str = false; }
        else if (*s == '"') in_str = true;
        else if (*s == '#') { while (*s && *s != '\n') s++; if (!*s) break; }
        else if (*s == '(' || *s == '[' || *s == '{') depth++;
        else if (*s == ')' || *s == ']' || *s == '}') depth--;
    }
    return depth <= 0;
}

static int run_source(const char *src, bool dump) {
    if (vm_run(src, dump)) { gfx_shutdown(); return 0; }
    gfx_shutdown();                       /* restore the terminal before printing the error */
    fflush(stdout);
    fprintf(stderr, "error: %s\n", vm.err);
    return 1;
}

static void repl(void) {
    bool tty = true;
#ifdef HAVE_ISATTY
    tty = isatty(0);
#endif
    if (tty) printf("Loom %s REPL (Ctrl-D to exit)\n", LOOM_VERSION);
    Buf src = {0};
    char line[4096];
    for (;;) {
        if (tty) { fputs(src.len ? "  ... " : "loom> ", stdout); fflush(stdout); }
        if (!fgets(line, sizeof line, stdin)) break;
        buf_add(&src, line, (int)strlen(line));
        if (!balanced(src.d)) continue;
        int end = src.len;
        while (end > 0 && (src.d[end - 1] == '\n' || src.d[end - 1] == ' ' || src.d[end - 1] == '\r')) end--;
        if (end == 0) { buf_free(&src); continue; }
        if (src.d[end - 1] != ';' && src.d[end - 1] != '}') buf_add(&src, ";", 1);
        if (vm_run(src.d, false)) {
            if (vm.last.t != V_NIL) {
                Buf out = {0};
                show_value(&out, vm.last, true, 0);
                printf("%s\n", out.d);
                buf_free(&out);
            }
        } else {
            fprintf(stderr, "error: %s\n", vm.err);
        }
        buf_free(&src);
    }
    if (tty) printf("\n");
}

static void usage(void) {
    puts("usage: loom [options] [script.loom]\n"
         "  (no arguments)   start the REPL\n"
         "  -e CODE          run CODE\n"
         "  --dis FILE       print the bytecode instead of running\n"
         "  --headless       never open the terminal display (deterministic, 120 frames by default)\n"
         "  --frames N       stop a game loop after N frames\n"
         "  --png FILE       save the last frame as a PNG when the program ends\n"
         "  --version        print version\n"
         "  --help           show this help\n"
         "environment: LOOM_GC_STRESS=1 collects garbage at every safe point (for debugging)");
}

int main(int argc, char **argv) {
    vm_init();
    bool dump = false, headless = false;
    long frames = 0;
    const char *path = NULL, *code = NULL, *png = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--version")) { printf("loom %s\n", LOOM_VERSION); return 0; }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(); return 0; }
        else if (!strcmp(argv[i], "--dis")) dump = true;
        else if (!strcmp(argv[i], "--headless")) headless = true;
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--png") && i + 1 < argc) png = argv[++i];
        else if (!strcmp(argv[i], "-e") && i + 1 < argc) code = argv[++i];
        else if (argv[i][0] == '-') { fprintf(stderr, "loom: unknown option '%s'\n", argv[i]); usage(); return 2; }
        else path = argv[i];
    }
    gfx_configure(headless, frames, png);
    if (code) {
        /* like the REPL, tolerate a missing trailing ';' */
        size_t n = strlen(code);
        while (n && (code[n - 1] == ' ' || code[n - 1] == '\n')) n--;
        char *full = malloc(n + 2);
        memcpy(full, code, n);
        full[n] = '\0';
        if (n && full[n - 1] != ';' && full[n - 1] != '}') strcat(full, ";");
        return run_source(full, dump);
    }
    if (path) {
        char *src = read_file(path);
        if (!src) return 2;
        int rc = run_source(src, dump);
        fflush(stdout);
        return rc;
    }
    repl();
    return 0;
}
