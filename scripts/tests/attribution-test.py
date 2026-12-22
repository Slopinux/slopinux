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
GITHUB = "Merge pull request #2 from Slopinux/upper\n\nUpper change"
MAIN = "refs/remotes/origin/main"
NOT_AUTOMATIC = "not Git's automatic result"


class Attribution(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Neither the user's Git configuration nor a calling hook may matter.
        for key in [key for key in os.environ if key.startswith("GIT_")]:
            del os.environ[key]
        os.environ.update(GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
        work = Path(os.environ.get("BUILD", "build"))
        work.mkdir(parents=True, exist_ok=True)
        scratch = tempfile.TemporaryDirectory(dir=work)
        cls.addClassCleanup(scratch.cleanup)
        cls.root = scratch.name
        cls.git("init", "-q")
        cls.tree = cls.git("mktree")
        cls.base = cls.commit("legacy commit without credit")
        cls.git("update-ref", MAIN, cls.base)

    @classmethod
    def git(cls, *args, data=""):
        return subprocess.check_output(
            ["git", "-c", "user.name=Test", "-c", "user.email=test@example.org",
             *args], cwd=cls.root, input=data, text=True).strip()

    @classmethod
    def commit(cls, message, *parents, files=None):
        tree = cls.tree if files is None else cls.git("mktree", data="".join(
            f"100644 blob {cls.git('hash-object', '-w', '--stdin', data=text)}\t{name}\n"
            for name, text in files.items()))
        args = [arg for parent in parents for arg in ("-p", parent)]
        return cls.git("commit-tree", tree, *args, data=message + "\n")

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
        merge = self.commit("missing on merge", good, bad, files={"own": "work\n"})
        tip = self.commit("bring main in\n\n" + GOOD, merge, main)
        report = self.run_check(main, tip, 1)
        self.assertIn("4 commits checked, 2 failed", report)
        self.assertIn(bad[:12], report)
        self.assertIn(merge[:12], report)
        self.assertNotIn(main[:12], report)

    def sides(self, ours, theirs):
        """Return two credited commits that change a shared ancestor."""
        root = self.commit("root\n\n" + GOOD, self.base, files={"f": "base\n"})
        return [self.commit("side\n\n" + GOOD, root, files=files) for files in (ours, theirs)]

    def test_automatic_merge_needs_no_credit(self):
        ours, theirs = self.sides({"f": "base\n", "a": "1\n"}, {"f": "base\n", "b": "2\n"})
        both = {"f": "base\n", "a": "1\n", "b": "2\n"}
        clean = self.commit(GITHUB, ours, theirs, files=both)
        self.assertIn("4 commits checked, 0 failed", self.run_check(self.base, clean, 0))

        for name, files in [("extra file", {**both, "c": "3\n"}),
                            ("changed file", {**both, "a": "evil\n"}),
                            ("dropped side", {"f": "base\n", "a": "1\n"})]:
            with self.subTest(name=name):
                evil = self.commit(GITHUB, ours, theirs, files=files)
                report = self.run_check(self.base, evil, 1)
                self.assertIn(f"{evil[:12]}: ", report)
                self.assertIn(NOT_AUTOMATIC, report)
                self.assertIn("4 commits checked, 1 failed", report)

        # A credit that is present is always validated.
        for credit, reason in [(WRONG, "wrong address"),
                               ("Co-Authored-By: Alex <alex@example.org>", "missing"),
                               ("Co-Authored-By: GPT-6", "malformed")]:
            with self.subTest(credit=credit):
                tip = self.commit(GITHUB + "\n\n" + credit, ours, theirs, files=both)
                self.assertIn(reason, self.run_check(self.base, tip, 1))

    def test_resolved_conflict_needs_credit(self):
        ours, theirs = self.sides({"f": "ours\n"}, {"f": "theirs\n"})
        union = {"f": "ours\ntheirs\n"}
        # Attributes that would settle the conflict must not make it automatic.
        for place in (".gitattributes", ".git/info/attributes"):
            path = Path(self.root, place)
            path.parent.mkdir(exist_ok=True)
            path.write_text("* merge=union\n")
            self.addCleanup(path.unlink)
        for files in (union, {"f": "ours\n"}):
            tip = self.commit(GITHUB, ours, theirs, files=files)
            self.assertIn(NOT_AUTOMATIC, self.run_check(self.base, tip, 1))
        tip = self.commit(GITHUB + "\n\n" + GOOD, ours, theirs, files=union)
        self.run_check(self.base, tip, 0)

    def test_other_merges_need_credit(self):
        sides = [self.commit("side\n\n" + GOOD, self.base, files={name: "x\n"})
                 for name in "abc"]
        octopus = self.commit("octopus", *sides, files={name: "x\n" for name in "abc"})
        root = self.commit("unrelated root\n\n" + GOOD, files={"r": "x\n"})
        unrelated = self.commit("unrelated", sides[0], root, files={"a": "x\n", "r": "x\n"})
        for tip in (octopus, unrelated):
            self.assertIn(NOT_AUTOMATIC, self.run_check(self.base, tip, 1))

    def test_newer_main_in_stacked_pr(self):
        lower = self.commit("lower PR\n\n" + GOOD, self.base)
        upper = self.commit("upper PR\n\n" + GOOD, lower)
        newer = self.commit("uncredited on main", self.base)
        self.git("update-ref", MAIN, newer)
        self.addCleanup(self.git, "update-ref", MAIN, self.base)
        tip = self.commit("bring main in\n\n" + GOOD, upper, newer)
        self.assertIn("2 commits checked, 0 failed", self.run_check(lower, tip, 0))

    def test_missing_main_fails_closed(self):
        tip = self.commit("change\n\n" + GOOD, self.base)
        self.git("update-ref", "-d", MAIN)
        self.addCleanup(self.git, "update-ref", MAIN, self.base)
        self.assertIn("origin/main is not available", self.run_check(self.base, tip, 1))

    def test_divider_line_is_text(self):
        body = "change\n\nbefore\n--- a/file\nafter\n\n"
        self.run_check(self.base, self.commit(body + GOOD, self.base), 0)
        self.assertIn("wrong address", self.run_check(
            self.base, self.commit(body + WRONG, self.base), 1))

    def test_bad_revision_fails_closed(self):
        self.assertIn("Git could not read", self.run_check(self.base, "no-such-ref", 1))


if __name__ == "__main__":
    unittest.main()
