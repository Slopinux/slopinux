#!/usr/bin/env python3
"""Exercise real Git trailers and branch history in a disposable repository."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

CHECK = Path(__file__).resolve().parents[1] / "check-attribution.py"
GOOD = "Co-Authored-By: Codex GPT-6 <noreply@openai.com>"
WRONG = "Co-Authored-By: DeepSeek V4 <noreply@anthropic.com>"


class Attribution(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        work = Path(os.environ.get("BUILD", "build"))
        work.mkdir(parents=True, exist_ok=True)
        scratch = tempfile.TemporaryDirectory(dir=work)
        cls.addClassCleanup(scratch.cleanup)
        cls.root = scratch.name
        cls.git("init", "-q")
        cls.tree = cls.git("mktree")
        cls.base = cls.commit("legacy commit without credit")

    @classmethod
    def git(cls, *args, data=""):
        return subprocess.check_output(
            ["git", "-c", "user.name=Test", "-c", "user.email=test@example.org",
             *args], cwd=cls.root, input=data, text=True).strip()

    @classmethod
    def commit(cls, message, *parents):
        args = [arg for parent in parents for arg in ("-p", parent)]
        return cls.git("commit-tree", cls.tree, *args, data=message + "\n")

    def run_check(self, base, head, result):
        proc = subprocess.run([sys.executable, CHECK, base, head], cwd=self.root,
                              text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(proc.returncode, result, proc.stdout)
        return proc.stdout

    def test_allowed(self):
        for credit in [GOOD, "co-authored-by: Claude Opus 5.5 <noreply@anthropic.com>",
                       "Co-Authored-By: DeepSeek V4 <noreply@deepseek.com>",
                       "Co-Authored-By: OpenCode (DeepSeek V4) <noreply@opencode.ai>",
                       "Co-Authored-By: Gemini <noreply@google.com>",
                       "Co-Authored-By: Alex Doe <alex@example.org>\n" + GOOD]:
            with self.subTest(credit=credit):
                tip = self.commit("change\n\n" + credit, self.base)
                self.assertIn("1 commits checked, 0 failed", self.run_check(self.base, tip, 0))

    def test_bad_credits(self):
        for credit, reason in [
                ("", "missing"), (GOOD + "\n\nmore prose", "missing"),
                ("Co-Authored-By: Alex <alex@example.org>", "missing"),
                ("Co-Authored-By: GPT-6", "malformed"),
                ("Co-Authored-By: DeepSeek V4 <noreply@anthropic.com>", "wrong address"),
                ("Co-Authored-By: DeepSeek V4 <noreply@openai.com>", "wrong address"),
                ("Co-Authored-By: GPT-6 <noreply@openai.com.example>", "wrong address"),
                ("Co-Authored-By: GPT-6 <other@openai.com>", "wrong address"),
                ("Co-Authored-By: Claude GPT <noreply@openai.com>", "contradictory"),
                (GOOD + "\nCo-Authored-By: Claude <noreply@anthropic.com>", "conflicting"),
                (GOOD + "\nCo-Authored-By: GPT-5 <noreply@openai.com>", "conflicting"),
                (GOOD + "\nCo-Authored-By missing colon", "malformed"),
                (GOOD + "\nCo-Authored-By: bad", "malformed")]:
            with self.subTest(credit=credit):
                tip = self.commit("change\n\n" + credit, self.base)
                self.assertIn(reason, self.run_check(self.base, tip, 1))

    def test_range_includes_side_branch_and_merge(self):
        main = self.commit("earlier main change", self.base)
        good = self.commit("change\n\n" + GOOD, self.base)
        bad = self.commit("missing on side branch", self.base)
        merge = self.commit("missing on merge", good, bad)
        tip = self.commit("bring main in\n\n" + GOOD, merge, main)
        report = self.run_check(main, tip, 1)
        self.assertIn("4 commits checked, 2 failed", report)
        self.assertIn(bad[:12], report)
        self.assertIn(merge[:12], report)
        self.assertNotIn(main[:12], report)

    def test_divider_line_is_text(self):
        body = "change\n\nbefore\n--- a/file\nafter\n\n"
        self.run_check(self.base, self.commit(body + GOOD, self.base), 0)
        self.assertIn("wrong address", self.run_check(
            self.base, self.commit(body + WRONG, self.base), 1))

    def test_bad_revision_fails_closed(self):
        self.assertIn("Git could not read", self.run_check(self.base, "no-such-ref", 1))


if __name__ == "__main__":
    unittest.main()
