"""Turns Loom source text into a flat list of tokens."""
import re
from dataclasses import dataclass

from .errors import LoomError

KEYWORDS = {"let", "fn", "if", "else", "while", "return", "break", "continue",
            "true", "false", "nil", "and", "or", "not"}

TOKEN_RE = re.compile(r"""
    (?P<COMMENT>\#[^\n]*)
  | (?P<NL>\n)
  | (?P<WS>[ \t\r]+)
  | (?P<NUM>\d+(?:\.\d+)?)
  | (?P<STR>"(?:\\.|[^"\\\n])*")
  | (?P<ID>[A-Za-z_]\w*)
  | (?P<OP>==|!=|<=|>=|[-+*/%<>=(){}\[\],;])
  | (?P<BAD>.)
""", re.VERBOSE)

ESCAPES = {"n": "\n", "t": "\t", '"': '"', "\\": "\\"}


@dataclass
class Token:
    kind: str   # NUM STR ID KW OP EOF
    value: object
    line: int


def tokenize(src):
    tokens, line = [], 1
    for m in TOKEN_RE.finditer(src):
        kind, text = m.lastgroup, m.group()
        if kind == "NL":
            line += 1
        elif kind in ("WS", "COMMENT"):
            continue
        elif kind == "BAD":
            raise LoomError(f"unexpected character {text!r}", line)
        elif kind == "NUM":
            tokens.append(Token("NUM", float(text) if "." in text else int(text), line))
        elif kind == "STR":
            body = re.sub(r"\\(.)", lambda e: ESCAPES.get(e.group(1), e.group(1)), text[1:-1])
            tokens.append(Token("STR", body, line))
        elif kind == "ID":
            tokens.append(Token("KW" if text in KEYWORDS else "ID", text, line))
        else:
            tokens.append(Token("OP", text, line))
    tokens.append(Token("EOF", None, line))
    return tokens
