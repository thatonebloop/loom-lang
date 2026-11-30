# Loom 🧵

A small but complete programming language, written in pure Python with zero dependencies.

Source code goes through a full pipeline: **lexer → Pratt parser → bytecode compiler → stack VM**, with lexical closures, first-class functions, lists, `break`/`continue`, higher-order builtins, line-accurate errors, and a bytecode disassembler.

```
fn make_counter(step) {
    let n = 0;
    return fn() { n = n + step; return n; };
}
let by10 = make_counter(10);
by10();
print(by10());   # 20
```

## Run it

```bash
python -m loom                      # REPL
python -m loom examples/sieve.loom  # run a file
python -m loom examples/fib.loom --dis   # show the bytecode
python -m unittest discover -s tests -t .  # run tests
```

Requires Python 3.9+.

## Architecture

| Stage | File | What it does |
|---|---|---|
| Lexer | `loom/lexer.py` | Regex tokenizer, string escapes, `#` comments, line tracking |
| Parser | `loom/parser.py` | Recursive descent + precedence climbing. AST nodes are `(kind, line, ...)` tuples |
| Compiler | `loom/compiler.py` | AST → flat bytecode per function (`Code` objects), jump patching, scope unwinding for `break`/`continue` |
| VM | `loom/vm.py` | Value stack + call frames + environment chains. Re-entrant, so builtins like `map` can call Loom closures |
| CLI | `loom/__main__.py` | REPL (multi-line aware), file runner, `--dis` disassembler |

### Bytecode

```
== f(a) ==
0000  L1   LOAD      'a'
0001  L1   LOAD      'x'
0002  L1   BIN       '+'
0003  L1   RET
```

Opcodes: `CONST LOAD DEFINE STORE POP DUP BIN NEG NOT JMP JMPF JMPF_KEEP JMPT_KEEP LIST INDEX SETINDEX MAKEFN ENTER EXIT CALL RET`.

Closures work because `MAKEFN` captures the current environment and every `CALL` creates a child environment of the captured one. Block scopes are `ENTER`/`EXIT` pairs, which the compiler balances when you `break` out of nested blocks.

## Language tour

- Values: numbers (int/float), strings, `true`/`false`/`nil`, lists, functions. Only `nil` and `false` are falsy.
- Statements: `let`, assignment, `if`/`else if`/`else`, `while`, `break`, `continue`, `return`, blocks, `fn name(...) {}`.
- Expressions: arithmetic, comparison, `and`/`or` (short-circuit), `not`, indexing, calls, list literals, anonymous `fn(x) { ... }`.
- Builtins: `print len push pop range str num map filter reduce sort join split type sqrt floor clock`.

See [`examples/`](examples) for closures, a sieve of Eratosthenes, quicksort and Fibonacci.

## Ideas for extending it

- Maps/dictionaries and a `for x in xs` loop
- Constant folding and peephole optimization in the compiler
- Replace environment chains with resolved slots + upvalues (as in clox)
- A `--trace` flag that prints the stack at each instruction
