"""CLI: `python -m loom [file] [--dis]` or no args for the REPL."""
import sys

from .compiler import compile_source
from .errors import LoomError
from .vm import VM, show


def balanced(src):
    depth = 0
    in_str = False
    for ch in src:
        if ch == '"':
            in_str = not in_str
        elif not in_str and ch in "([{":
            depth += 1
        elif not in_str and ch in ")]}":
            depth -= 1
    return depth <= 0


def repl():
    vm = VM()
    print("Loom REPL — Ctrl-D to exit")
    while True:
        try:
            src = input("loom> ")
            while not balanced(src):
                src += "\n" + input("  ... ")
        except (EOFError, KeyboardInterrupt):
            print()
            return
        if not src.strip():
            continue
        if not src.rstrip().endswith((";", "}")):
            src += ";"
        try:
            result = vm.run(src)
            if result is not None:
                print(show(result))
        except LoomError as e:
            print(f"error: {e}")


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    args = [a for a in argv if not a.startswith("--")]
    if not args:
        return repl()
    with open(args[0]) as fh:
        src = fh.read()
    try:
        if "--dis" in argv:
            print(compile_source(src).disassemble())
        else:
            VM().run(src)
    except LoomError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
