#!/usr/bin/env python3
"""Check host-runner argv construction without launching tests or compilers."""
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("host_tests", Path(__file__).with_name("run_host_tests.py"))
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class Arguments(unittest.TestCase):
    def command(self, *args, toolkit="/tmp/patched toolkit"):
        return runner.command(["installer/tools/lod_hooks_test.py", *args],
                              {"toolkit": toolkit}, "/tmp/test scratch")

    def test_toolkit_path_remains_one_argument(self):
        argv, why = self.command("--lifter", "{toolkit}/tools/ppu_lifter.py", "--native")
        self.assertEqual(why, "")
        self.assertEqual(argv[-3:], ["--lifter", "/tmp/patched toolkit/tools/ppu_lifter.py", "--native"])
        argv, why = self.command("--loader", "{toolkit}/runtime/ppu/ppu_loader.cpp")
        self.assertEqual(why, "")
        self.assertEqual(argv[-1], "/tmp/patched toolkit/runtime/ppu/ppu_loader.cpp")

    def test_exact_and_mixed_placeholders(self):
        argv, why = self.command("{scratch}", "{toolkit}", "{scratch}/{toolkit}")
        self.assertEqual(why, "")
        self.assertEqual(argv[-3:], ["/tmp/test scratch", "/tmp/patched toolkit",
                                    "/tmp/test scratch//tmp/patched toolkit"])

    def test_missing_toolkit_refuses_launch(self):
        for value in (None, ""):
            for arg in ("{toolkit}", "{toolkit}/tools/ppu_lifter.py"):
                with self.subTest(value=value, arg=arg):
                    self.assertEqual(self.command(arg, toolkit=value), (None, "needs --toolkit"))

    def test_other_missing_declared_values(self):
        for key in ("font", "fake_tool", "launcher"):
            with self.subTest(key=key):
                self.assertEqual(self.command("{" + key + "}/file"),
                                 (None, "needs --" + key.replace("_", "-")))

    def test_literal_arguments_are_preserved(self):
        args = ["plain", "with spaces", "{literal}/file", "$(echo unsafe)", "{a,b}"]
        argv, why = self.command(*args)
        self.assertEqual(why, "")
        self.assertEqual(argv[-len(args):], args)

    def test_unknown_exact_placeholder_still_refuses_launch(self):
        self.assertEqual(self.command("{unknown}"), (None, "needs --unknown"))


class FailureLines(unittest.TestCase):
    def test_marks_are_listed_in_order(self):
        out = "PASS a\nFAIL b (1.0 s)\nnoise\nTraceback (most recent call last):\n  x\nAssertionError: y\nRESULT FAIL (1 failed)\n"
        got = runner.failure_lines(out)
        self.assertEqual(got.splitlines()[:4], ["failure lines (3):", "FAIL b (1.0 s)",
                                               "Traceback (most recent call last):", "AssertionError: y"])
        self.assertNotIn("PASS a", got)
        self.assertNotIn("noise", got)

    def test_other_marks_and_no_marks(self):
        for line in ("not ok 3 - x", "1 test FAILED", "  FAIL: test_x (m.C)"):
            with self.subTest(line=line):
                self.assertIn(line, runner.failure_lines("a\n" + line + "\n"))
        self.assertEqual(runner.failure_lines("PASS a\nRESULT ok (0 failed)\n"), "")
        self.assertEqual(runner.failure_lines(""), "")

    def test_cap_is_stated(self):
        out = "".join(f"FAIL case{i}\n" for i in range(5))
        got = runner.failure_lines(out, cap=3)
        self.assertIn("failure lines (5, first 3 shown):", got)
        self.assertIn("FAIL case2", got)
        self.assertNotIn("FAIL case3", got)


if __name__ == "__main__":
    unittest.main()
