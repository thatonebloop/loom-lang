"""Pratt/recursive-descent parser. AST nodes are tuples: (kind, line, ...)."""
from .errors import LoomError
from .lexer import tokenize

BINARY = {"or": 1, "and": 2, "==": 3, "!=": 3, "<": 4, "<=": 4, ">": 4, ">=": 4,
          "+": 5, "-": 5, "*": 6, "/": 6, "%": 6}


class Parser:
    def __init__(self, src):
        self.toks = tokenize(src)
        self.i = 0

    # -- helpers ---------------------------------------------------------
    @property
    def tok(self):
        return self.toks[self.i]

    def is_(self, value, kinds=("OP", "KW")):
        return self.tok.kind in kinds and self.tok.value == value

    def eat(self, value):
        if self.is_(value):
            self.i += 1
            return True
        return False

    def expect(self, value):
        if not self.eat(value):
            got = "end of input" if self.tok.kind == "EOF" else repr(self.tok.value)
            raise LoomError(f"expected {value!r}, got {got}", self.tok.line)

    def ident(self):
        if self.tok.kind != "ID":
            raise LoomError("expected identifier", self.tok.line)
        self.i += 1
        return self.toks[self.i - 1].value

    # -- statements ------------------------------------------------------
    def program(self):
        stmts = []
        while self.tok.kind != "EOF":
            stmts.append(self.statement())
        return stmts

    def block(self):
        line = self.tok.line
        self.expect("{")
        body = []
        while not self.is_("}"):
            if self.tok.kind == "EOF":
                raise LoomError("unterminated block", line)
            body.append(self.statement())
        self.expect("}")
        return ("block", line, body)

    def statement(self):
        t = self.tok
        line = t.line
        if t.kind == "KW":
            if t.value == "let":
                self.i += 1
                name = self.ident()
                self.expect("=")
                e = self.expr()
                self.expect(";")
                return ("let", line, name, e)
            if t.value == "fn" and self.toks[self.i + 1].kind == "ID":
                self.i += 1
                name = self.ident()
                params, body = self.fn_tail()
                return ("fn", line, name, params, body)
            if t.value == "if":
                return self.if_stmt()
            if t.value == "while":
                self.i += 1
                cond = self.expr()
                return ("while", line, cond, self.block())
            if t.value == "return":
                self.i += 1
                e = ("lit", line, None) if self.is_(";") else self.expr()
                self.expect(";")
                return ("return", line, e)
            if t.value in ("break", "continue"):
                self.i += 1
                self.expect(";")
                return (t.value, line)
        if self.is_("{"):
            return self.block()
        e = self.expr()
        self.expect(";")
        return ("expr", line, e)

    def if_stmt(self):
        line = self.tok.line
        self.expect("if")
        cond = self.expr()
        then = self.block()
        other = None
        if self.eat("else"):
            other = self.if_stmt() if self.is_("if") else self.block()
        return ("if", line, cond, then, other)

    def fn_tail(self):
        self.expect("(")
        params = []
        while not self.is_(")"):
            params.append(self.ident())
            if not self.eat(","):
                break
        self.expect(")")
        return params, self.block()

    # -- expressions -----------------------------------------------------
    def expr(self):
        left = self.binary(0)
        if self.is_("="):
            line = self.tok.line
            if left[0] not in ("var", "index"):
                raise LoomError("invalid assignment target", line)
            self.i += 1
            return ("assign", line, left, self.expr())
        return left

    def binary(self, min_prec):
        left = self.unary()
        while True:
            t = self.tok
            prec = BINARY.get(t.value) if t.kind in ("OP", "KW") else None
            if prec is None or prec <= min_prec:
                return left
            self.i += 1
            right = self.binary(prec)
            kind = t.value if t.value in ("and", "or") else "bin"
            left = (kind, t.line, left, right) if kind != "bin" else ("bin", t.line, t.value, left, right)

    def unary(self):
        t = self.tok
        if t.kind in ("OP", "KW") and t.value in ("-", "not"):
            self.i += 1
            return ("un", t.line, t.value, self.unary())
        return self.postfix(self.primary())

    def postfix(self, e):
        while True:
            line = self.tok.line
            if self.eat("("):
                args = []
                while not self.is_(")"):
                    args.append(self.expr())
                    if not self.eat(","):
                        break
                self.expect(")")
                e = ("call", line, e, args)
            elif self.eat("["):
                idx = self.expr()
                self.expect("]")
                e = ("index", line, e, idx)
            else:
                return e

    def primary(self):
        t = self.tok
        self.i += 1
        if t.kind in ("NUM", "STR"):
            return ("lit", t.line, t.value)
        if t.kind == "ID":
            return ("var", t.line, t.value)
        if t.kind == "KW":
            if t.value in ("true", "false", "nil"):
                return ("lit", t.line, {"true": True, "false": False, "nil": None}[t.value])
            if t.value == "fn":
                params, body = self.fn_tail()
                return ("lambda", t.line, params, body)
        if t.kind == "OP":
            if t.value == "(":
                e = self.expr()
                self.expect(")")
                return e
            if t.value == "[":
                items = []
                while not self.is_("]"):
                    items.append(self.expr())
                    if not self.eat(","):
                        break
                self.expect("]")
                return ("list", t.line, items)
        got = "end of input" if t.kind == "EOF" else repr(t.value)
        raise LoomError(f"unexpected {got}", t.line)


def parse(src):
    return Parser(src).program()
