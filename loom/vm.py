"""A stack-based bytecode virtual machine with lexical closures."""
import math
import operator
import time

from .compiler import Code, compile_source
from .errors import LoomError

MAX_DEPTH = 800


class Env:
    __slots__ = ("vars", "parent")

    def __init__(self, parent=None):
        self.vars, self.parent = {}, parent

    def lookup(self, name):
        e = self
        while e:
            if name in e.vars:
                return e
            e = e.parent
        return None


class Closure:
    def __init__(self, code, env):
        self.code, self.env = code, env

    def __repr__(self):
        return f"<fn {self.code.name}>"


class Frame:
    __slots__ = ("code", "ip", "env")

    def __init__(self, code, env):
        self.code, self.ip, self.env = code, 0, env


def show(v):
    """Human-readable rendering of a Loom value."""
    if v is None:
        return "nil"
    if v is True:
        return "true"
    if v is False:
        return "false"
    if isinstance(v, list):
        return "[" + ", ".join(show_q(x) for x in v) + "]"
    return str(v)


def show_q(v):
    return '"' + v + '"' if isinstance(v, str) else show(v)


def truthy(v):
    return v is not None and v is not False


def _div(a, b):
    if b == 0:
        raise ZeroDivisionError
    if isinstance(a, int) and isinstance(b, int) and a % b == 0:
        return a // b
    return a / b


def _is_num(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def _eq(a, b):
    if _is_num(a) and _is_num(b):
        return a == b
    return type(a) is type(b) and a == b


NUM_OPS = {"-": operator.sub, "*": operator.mul, "/": _div, "%": operator.mod,
           "<": operator.lt, "<=": operator.le, ">": operator.gt, ">=": operator.ge}


def type_name(v):
    if v is None: return "nil"
    if isinstance(v, bool): return "bool"
    if isinstance(v, (int, float)): return "number"
    if isinstance(v, str): return "string"
    if isinstance(v, list): return "list"
    return "function"


class VM:
    def __init__(self, out=print):
        self.out = out
        self.globals = Env()
        self.frames = []
        self.stack = []
        self.last = None
        self._install_builtins()

    # -- builtins ----------------------------------------------------
    def _install_builtins(self):
        def b_print(*a):
            self.out(" ".join(a_ if isinstance(a_, str) else show(a_) for a_ in a))

        def b_len(x):
            return len(x)

        def b_push(xs, v):
            xs.append(v)
            return xs

        def b_pop(xs):
            return xs.pop()

        def b_range(a, b=None, step=1):
            return list(range(a)) if b is None else list(range(a, b, step))

        def b_str(x):
            return x if isinstance(x, str) else show(x)

        def b_num(x):
            f = float(x)
            return int(f) if f.is_integer() and "." not in str(x) else f

        def b_map(f, xs):
            return [self.call(f, [x]) for x in xs]

        def b_filter(f, xs):
            return [x for x in xs if truthy(self.call(f, [x]))]

        def b_reduce(f, xs, init):
            for x in xs:
                init = self.call(f, [init, x])
            return init

        def b_sort(xs, key=None):
            if key is None:
                return sorted(xs)
            return sorted(xs, key=lambda x: self.call(key, [x]))

        def b_join(xs, sep=""):
            return sep.join(b_str(x) for x in xs)

        def b_split(s, sep=" "):
            return s.split(sep)

        table = {"print": b_print, "len": b_len, "push": b_push, "pop": b_pop,
                 "range": b_range, "str": b_str, "num": b_num, "map": b_map,
                 "filter": b_filter, "reduce": b_reduce, "sort": b_sort,
                 "join": b_join, "split": b_split, "type": type_name,
                 "sqrt": math.sqrt, "floor": math.floor, "clock": time.perf_counter}
        self.globals.vars.update(table)

    # -- public API --------------------------------------------------
    def run(self, src):
        return self.run_code(compile_source(src))

    def run_code(self, code):
        self.last = None
        self.frames, self.stack = [], []
        self.frames.append(Frame(code, self.globals))
        self._loop(0)
        return self.last

    def call(self, fn, args):
        """Call any Loom value from Python (used by map/filter/reduce)."""
        if callable(fn) and not isinstance(fn, Closure):
            return fn(*args)
        if not isinstance(fn, Closure):
            raise LoomError(f"{show(fn)} is not callable")
        base = len(self.frames)
        self._enter(fn, args, 0)
        return self._loop(base)

    # -- machinery ---------------------------------------------------
    def _enter(self, fn, args, line):
        if len(args) != len(fn.code.params):
            raise LoomError(f"{fn.code.name}() takes {len(fn.code.params)} argument(s), got {len(args)}", line)
        if len(self.frames) >= MAX_DEPTH:
            raise LoomError("stack overflow", line)
        env = Env(fn.env)
        env.vars.update(zip(fn.code.params, args))
        self.frames.append(Frame(fn.code, env))

    def _loop(self, base):
        frames, stack = self.frames, self.stack
        line = 0
        try:
            while len(frames) > base:
                f = frames[-1]
                op, arg, line = f.code.instrs[f.ip]
                f.ip += 1
                if op == "CONST":
                    stack.append(arg)
                elif op == "LOAD":
                    e = f.env.lookup(arg)
                    if e is None:
                        raise LoomError(f"undefined variable '{arg}'", line)
                    stack.append(e.vars[arg])
                elif op == "DEFINE":
                    f.env.vars[arg] = stack.pop()
                elif op == "STORE":
                    e = f.env.lookup(arg)
                    if e is None:
                        raise LoomError(f"assignment to undefined variable '{arg}'", line)
                    e.vars[arg] = stack.pop()
                elif op == "POP":
                    self.last = stack.pop()
                elif op == "DUP":
                    stack.append(stack[-1])
                elif op == "BIN":
                    b, a = stack.pop(), stack.pop()
                    stack.append(self._binary(arg, a, b))
                elif op == "NEG":
                    v = stack.pop()
                    self._need_num(v, "-")
                    stack.append(-v)
                elif op == "NOT":
                    stack.append(not truthy(stack.pop()))
                elif op == "JMP":
                    f.ip = arg
                elif op == "JMPF":
                    if not truthy(stack.pop()):
                        f.ip = arg
                elif op == "JMPF_KEEP":
                    if truthy(stack[-1]):
                        stack.pop()
                    else:
                        f.ip = arg
                elif op == "JMPT_KEEP":
                    if truthy(stack[-1]):
                        f.ip = arg
                    else:
                        stack.pop()
                elif op == "LIST":
                    items = stack[len(stack) - arg:]
                    del stack[len(stack) - arg:]
                    stack.append(items)
                elif op == "INDEX":
                    i, o = stack.pop(), stack.pop()
                    stack.append(self._index(o, i))
                elif op == "SETINDEX":
                    v, i, o = stack.pop(), stack.pop(), stack.pop()
                    if not isinstance(o, list):
                        raise LoomError("only lists support index assignment", line)
                    o[self._idx(o, i)] = v
                    stack.append(v)
                elif op == "MAKEFN":
                    stack.append(Closure(arg, f.env))
                elif op == "ENTER":
                    f.env = Env(f.env)
                elif op == "EXIT":
                    f.env = f.env.parent
                elif op == "CALL":
                    args = stack[len(stack) - arg:]
                    del stack[len(stack) - arg:]
                    fn = stack.pop()
                    if isinstance(fn, Closure):
                        self._enter(fn, args, line)
                    elif callable(fn):
                        stack.append(fn(*args))
                    else:
                        raise LoomError(f"{show(fn)} is not callable", line)
                elif op == "RET":
                    v = stack.pop()
                    frames.pop()
                    if len(frames) == base:
                        return v
                    stack.append(v)
                else:  # pragma: no cover
                    raise LoomError(f"bad opcode {op}", line)
        except LoomError:
            raise
        except ZeroDivisionError:
            raise LoomError("division by zero", line) from None
        except (TypeError, ValueError, IndexError, KeyError, AttributeError) as e:
            raise LoomError(f"runtime error: {e}", line) from None

    @staticmethod
    def _need_num(v, op):
        if isinstance(v, bool) or not isinstance(v, (int, float)):
            raise TypeError(f"operator '{op}' needs numbers, got {type_name(v)}")

    def _binary(self, op, a, b):
        if op == "==":
            return _eq(a, b)
        if op == "!=":
            return not _eq(a, b)
        if op == "+":
            if isinstance(a, str) or isinstance(b, str):
                if isinstance(a, str) and isinstance(b, str):
                    return a + b
                raise TypeError("cannot add string and " + type_name(b if isinstance(a, str) else a) + " (use str())")
            if isinstance(a, list) and isinstance(b, list):
                return a + b
            self._need_num(a, op); self._need_num(b, op)
            return a + b
        if op in ("<", "<=", ">", ">=") and isinstance(a, str) and isinstance(b, str):
            return NUM_OPS[op](a, b)
        self._need_num(a, op)
        self._need_num(b, op)
        return NUM_OPS[op](a, b)

    @staticmethod
    def _idx(o, i):
        if isinstance(i, bool) or not isinstance(i, int):
            raise TypeError("index must be an integer")
        if not -len(o) <= i < len(o):
            raise IndexError(f"index {i} out of range (length {len(o)})")
        return i

    def _index(self, o, i):
        if not isinstance(o, (list, str)):
            raise TypeError(f"cannot index {type_name(o)}")
        return o[self._idx(o, i)]
