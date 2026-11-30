"""Compiles the AST to bytecode for the stack VM."""
from .errors import LoomError
from .parser import parse


class Code:
    def __init__(self, name, params):
        self.name, self.params = name, params
        self.instrs = []  # (op, arg, line)

    def disassemble(self, indent=""):
        out = [f"{indent}== {self.name}({', '.join(self.params)}) =="]
        subs = []
        for i, (op, arg, line) in enumerate(self.instrs):
            if isinstance(arg, Code):
                subs.append(arg)
                arg = f"<fn {arg.name}>"
            out.append(f"{indent}{i:04d}  L{line:<3} {op:<9} {'' if arg is None else repr(arg)}")
        for s in subs:
            out.append(s.disassemble(indent + "    "))
        return "\n".join(out)


class Loop:
    def __init__(self, depth, start):
        self.depth, self.start, self.breaks = depth, start, []


class Compiler:
    def __init__(self, name="<main>", params=()):
        self.code = Code(name, list(params))
        self.depth = 0
        self.loops = []

    def emit(self, op, arg=None, line=0):
        self.code.instrs.append((op, arg, line))
        return len(self.code.instrs) - 1

    def here(self):
        return len(self.code.instrs)

    def patch(self, at):
        op, _, line = self.code.instrs[at]
        self.code.instrs[at] = (op, self.here(), line)

    # -- statements --------------------------------------------------
    def stmts(self, body):
        for s in body:
            getattr(self, "s_" + s[0])(s)

    def s_expr(self, n):
        self.expr(n[2])
        self.emit("POP", None, n[1])

    def s_let(self, n):
        self.expr(n[3])
        self.emit("DEFINE", n[2], n[1])

    def s_fn(self, n):
        self.emit("MAKEFN", self.function(n[2], n[3], n[4]), n[1])
        self.emit("DEFINE", n[2], n[1])

    def s_block(self, n):
        self.emit("ENTER", None, n[1])
        self.depth += 1
        self.stmts(n[2])
        self.depth -= 1
        self.emit("EXIT", None, n[1])

    def s_if(self, n):
        self.expr(n[2])
        jf = self.emit("JMPF", None, n[1])
        self.s_block(n[3])
        if n[4]:
            jend = self.emit("JMP", None, n[1])
            self.patch(jf)
            getattr(self, "s_" + n[4][0])(n[4])
            self.patch(jend)
        else:
            self.patch(jf)

    def s_while(self, n):
        loop = Loop(self.depth, self.here())
        self.loops.append(loop)
        self.expr(n[2])
        jf = self.emit("JMPF", None, n[1])
        self.s_block(n[3])
        self.emit("JMP", loop.start, n[1])
        self.patch(jf)
        for b in loop.breaks:
            self.patch(b)
        self.loops.pop()

    def _unwind(self, n, kind):
        if not self.loops:
            raise LoomError(f"'{kind}' outside of a loop", n[1])
        loop = self.loops[-1]
        for _ in range(self.depth - loop.depth):
            self.emit("EXIT", None, n[1])
        return loop

    def s_break(self, n):
        loop = self._unwind(n, "break")
        loop.breaks.append(self.emit("JMP", None, n[1]))

    def s_continue(self, n):
        loop = self._unwind(n, "continue")
        self.emit("JMP", loop.start, n[1])

    def s_return(self, n):
        self.expr(n[2])
        self.emit("RET", None, n[1])

    # -- expressions -------------------------------------------------
    def expr(self, n):
        getattr(self, "e_" + n[0])(n)

    def e_lit(self, n):
        self.emit("CONST", n[2], n[1])

    def e_var(self, n):
        self.emit("LOAD", n[2], n[1])

    def e_list(self, n):
        for item in n[2]:
            self.expr(item)
        self.emit("LIST", len(n[2]), n[1])

    def e_un(self, n):
        self.expr(n[3])
        self.emit("NEG" if n[2] == "-" else "NOT", None, n[1])

    def e_bin(self, n):
        self.expr(n[3])
        self.expr(n[4])
        self.emit("BIN", n[2], n[1])

    def e_and(self, n):
        self.expr(n[2])
        j = self.emit("JMPF_KEEP", None, n[1])
        self.expr(n[3])
        self.patch(j)

    def e_or(self, n):
        self.expr(n[2])
        j = self.emit("JMPT_KEEP", None, n[1])
        self.expr(n[3])
        self.patch(j)

    def e_call(self, n):
        self.expr(n[2])
        for a in n[3]:
            self.expr(a)
        self.emit("CALL", len(n[3]), n[1])

    def e_index(self, n):
        self.expr(n[2])
        self.expr(n[3])
        self.emit("INDEX", None, n[1])

    def e_assign(self, n):
        target = n[2]
        if target[0] == "var":
            self.expr(n[3])
            self.emit("DUP", None, n[1])
            self.emit("STORE", target[2], n[1])
        else:
            self.expr(target[2])
            self.expr(target[3])
            self.expr(n[3])
            self.emit("SETINDEX", None, n[1])

    def e_lambda(self, n):
        self.emit("MAKEFN", self.function("<lambda>", n[2], n[3]), n[1])

    def function(self, name, params, body):
        c = Compiler(name, params)
        c.stmts(body[2])
        c.emit("CONST", None, body[1])
        c.emit("RET", None, body[1])
        return c.code


def compile_source(src):
    c = Compiler()
    c.stmts(parse(src))
    c.emit("CONST", None)
    c.emit("RET")
    return c.code
