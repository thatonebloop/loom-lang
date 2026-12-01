# Loom 🧵

A small, complete programming language implemented **natively in C**. There is no host language: the whole toolchain — lexer, compiler, bytecode VM, garbage collector and standard library — builds into one self-contained `loom` executable that only needs libc.

```
fn make_counter(step) {
    let n = 0;
    return fn() { n = n + step; return n; };
}
let by10 = make_counter(10);
by10();
print(by10());   # 20
```

Loom is complex enough to run real programs. The repo includes a **Brainfuck interpreter written in Loom** (`examples/brainfuck.loom`) and an N-Queens solver.

## Build & run

```bash
make                        # builds ./loom (needs only a C11 compiler + make)
make test                   # 18 tests, run twice: normally and with GC stress
sudo make install           # optional: installs to /usr/local/bin

./loom examples/nqueens.loom
./loom -e 'print(map(fn(x) { return x * x; }, range(1, 6)))'
./loom --dis examples/fib.loom   # show the bytecode
./loom                           # REPL
```

## Language tour

```
# values: numbers (doubles), strings, true/false/nil, lists, functions
let xs = [3, 1, 2];
xs[0] = 9;
print(sort(xs), len(xs), xs[-1]);

# control flow
while i < 10 { if i % 2 == 0 { i = i + 1; continue; } break; }

# first-class functions and closures
let add = fn(a) { return fn(b) { return a + b; }; };
print(add(2)(3));

# higher-order builtins
print(reduce(fn(a, b) { return a + b; }, range(1, 101), 0));   # 5050
```

- **Statements:** `let`, assignment, `if / else if / else`, `while`, `break`, `continue`, `return`, blocks, `fn name(...) { }`
- **Expressions:** arithmetic, comparison, `and` / `or` (short-circuit), `not`, indexing (negative indices allowed), calls, list literals, anonymous `fn(x) { ... }`
- **Truthiness:** only `nil` and `false` are falsy
- **Equality:** numbers/strings/booleans by value, lists structurally, functions by identity
- **Numbers** are IEEE doubles. `%` is a remainder with the sign of the dividend (`-7 % 3 == -1`).
- **Builtins:** `print write input exit assert len type str num chr ord sqrt floor abs pow clock push pop range map filter reduce sort join split substr`

Errors report the source line: `error: [line 3] undefined variable 'nope'`.

## How it works

| File | Role |
|---|---|
| `src/lexer.c` | On-demand tokenizer with line tracking |
| `src/compiler.c` | Single-pass compiler: precedence-climbing parser that emits bytecode directly (no AST), jump patching, scope unwinding for `break`/`continue`, plus the disassembler |
| `src/vm.c` | Stack-based interpreter loop, call frames, closures, re-entrant `vm_call` so natives can call back into Loom |
| `src/object.c` | Heap objects, string interning, value printing, **mark-and-sweep garbage collector** |
| `src/builtins.c` | The native standard library |
| `src/main.c` | CLI, REPL (multi-line aware), `--dis`, `-e` |

**Closures** work because `MAKEFN` captures the current environment object and every call creates a child environment of it. Block scopes are `ENTER`/`EXIT` pairs, which the compiler balances when you `break`/`continue` out of nested blocks.

**Garbage collection:** every heap object lives on one list. A collection marks from the VM stack, the active frames' environments and the globals using an explicit work list (so deeply nested data can't overflow the C stack), then sweeps. Collections only start at *safe points* (function calls and backward jumps), never inside an allocation; natives that build results across callbacks (`map`, `filter`, `sort`, ...) keep their temporaries rooted on the VM stack.

### Debugging the GC

```bash
LOOM_GC_STRESS=1 ./loom program.loom   # collect at every safe point
```

The test suite runs in this mode, and was also run under AddressSanitizer + UBSan (CI does this on every push).

## Tests

`tests/cases/*.loom` must print exactly the matching `.out`; `tests/errors/*.loom` start with `# expect: <text>` and must fail with that message. Run with `make test`.

## Ideas for extending it

- Maps/dictionaries and `for x in xs`
- Resolve variables to slots at compile time (upvalues, as in clox) instead of walking environment chains
- Constant folding and a peephole optimizer
- A generational or incremental collector
- A module system (`import "file.loom"`)
