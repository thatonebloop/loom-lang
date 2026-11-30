import unittest

from loom import VM, LoomError


def run(src):
    out = []
    VM(out=out.append).run(src)
    return out


class TestLanguage(unittest.TestCase):
    def test_arithmetic_precedence(self):
        self.assertEqual(run("print(1 + 2 * 3 - 4 / 2);"), ["5"])

    def test_strings_and_concat_error(self):
        self.assertEqual(run('print("a" + "b");'), ["ab"])
        with self.assertRaises(LoomError):
            run('print("a" + 1);')

    def test_closures_keep_private_state(self):
        src = """
        fn counter() { let n = 0; return fn() { n = n + 1; return n; }; }
        let a = counter(); let b = counter();
        a(); a();
        print(a(), b());
        """
        self.assertEqual(run(src), ["3 1"])

    def test_recursion(self):
        src = "fn f(n) { if n < 2 { return n; } return f(n-1) + f(n-2); } print(f(15));"
        self.assertEqual(run(src), ["610"])

    def test_break_continue_unwind_scopes(self):
        src = """
        let i = 0; let s = 0;
        while true {
            i = i + 1;
            { let junk = 1; if i > 6 { break; } }
            if i % 2 == 0 { continue; }
            s = s + i;
        }
        print(s);
        """
        self.assertEqual(run(src), ["9"])

    def test_short_circuit(self):
        src = "fn boom() { print(\"boom\"); return true; } print(false and boom(), true or boom());"
        self.assertEqual(run(src), ["false true"])

    def test_lists_and_higher_order(self):
        src = "let xs = [3,1,2]; xs[0] = 9; print(sort(xs), map(fn(x){return x*x;}, xs));"
        self.assertEqual(run(src), ["[1, 2, 9] [81, 1, 4]"])

    def test_scoping(self):
        src = "let x = 1; { let x = 2; } print(x);"
        self.assertEqual(run(src), ["1"])

    def test_errors_have_line_numbers(self):
        with self.assertRaisesRegex(LoomError, r"line 2.*undefined variable"):
            run("let a = 1;\nprint(b);")
        with self.assertRaisesRegex(LoomError, "division by zero"):
            run("print(1 / 0);")
        with self.assertRaisesRegex(LoomError, "outside of a loop"):
            run("break;")

    def test_stack_overflow_is_catchable(self):
        with self.assertRaisesRegex(LoomError, "stack overflow"):
            run("fn f(n) { return f(n + 1); } f(0);")

    def test_arity(self):
        with self.assertRaisesRegex(LoomError, "takes 1"):
            run("fn f(a) { return a; } f(1, 2);")


if __name__ == "__main__":
    unittest.main()
