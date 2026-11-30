class LoomError(Exception):
    """Any lex, parse, compile or runtime error raised by Loom."""

    def __init__(self, msg, line=None):
        super().__init__(f"[line {line}] {msg}" if line else msg)
        self.line = line
