"""tools/pull_request.py の検査（標準ライブラリのみ・一時ディレクトリの git で実行）。

使い方: python3 -m unittest tools/test_pull_request.py
検査:
  1. git status -z の解釈（リネーム・空白を含むパス・未追跡）
  2. 対象（--include）の一致判定（完全一致・ディレクトリ配下）
  3. 対象外の変更があれば停止し、全て対象ならその対象だけを返すこと
  4. 一時リポジトリで、作業ツリー全体を無条件に stage しないこと（--dry-run の判定）
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import pull_request as pr  # noqa: E402


# {"責務":{"git":"一時リポジトリでgitを実行する"},
#  "処理":["指定ディレクトリで git を実行し、標準出力を返す"],
#  "引数":{"cwd":"リポジトリ","args":"gitの引数"},
#  "戻り値":{"out":"標準出力"},
#  "エラー":"終了コードが0以外なら CalledProcessError"}
def git(cwd: str, *args: str) -> str:
    return subprocess.run(
        ["git", *args], cwd=cwd, text=True, capture_output=True, encoding="utf-8", check=True
    ).stdout


class ParsePorcelainTest(unittest.TestCase):
    # {"責務":{"test_parse":"git status -z の解釈を検査する"},
    #  "処理":["未追跡・空白を含むパス・リネームの各形式を与える","新旧両方のパスが得られることを確かめる"]}
    def test_parse_variants(self) -> None:
        out = " M tools/a.py\0?? new dir/b c.txt\0R  new_name.py\0old_name.py\0"
        self.assertEqual(
            pr.parse_porcelain_z(out),
            ["tools/a.py", "new dir/b c.txt", "new_name.py", "old_name.py"],
        )

    # {"責務":{"test_empty":"変更が無い時は空の一覧を返すことを検査する"},
    #  "処理":["空文字を与える","空の一覧になることを確かめる"]}
    def test_empty(self) -> None:
        self.assertEqual(pr.parse_porcelain_z(""), [])


class PlanCommitTest(unittest.TestCase):
    # {"責務":{"test_clean":"変更が無ければ commit 対象も停止理由も無いことを検査する"},
    #  "処理":["変更なしで判定する","空の対象と空の停止理由を確かめる"]}
    def test_clean(self) -> None:
        self.assertEqual(pr.plan_commit([], []), ([], []))

    # {"責務":{"test_no_include":"--include 無しで変更があれば停止することを検査する"},
    #  "処理":["変更ありで対象無しを与える","全ての変更が停止理由になることを確かめる"]}
    def test_no_include_stops(self) -> None:
        specs, uncovered = pr.plan_commit(["a.py", "secret.env"], [])
        self.assertEqual(specs, [])
        self.assertEqual(uncovered, ["a.py", "secret.env"])

    # {"責務":{"test_partial_include_stops":"一部だけ対象にすると対象外が残って停止することを検査する"},
    #  "処理":["2つの変更のうち1つだけ対象にする","対象外の1つが停止理由になることを確かめる"]}
    def test_partial_include_stops(self) -> None:
        specs, uncovered = pr.plan_commit(["tools/a.py", "unrelated.txt"], ["tools/a.py"])
        self.assertEqual(specs, [])
        self.assertEqual(uncovered, ["unrelated.txt"])

    # {"責務":{"test_full_include":"全変更が対象に含まれる時だけ対象を返すことを検査する"},
    #  "処理":["ディレクトリ指定と完全一致の指定を与える","指定した pathspec がそのまま返ることを確かめる"]}
    def test_full_include(self) -> None:
        specs, uncovered = pr.plan_commit(
            ["tools/a.py", "tools/sub/b.py", "doc/x.md"], ["tools", "doc/x.md"]
        )
        self.assertEqual(uncovered, [])
        self.assertEqual(specs, ["tools", "doc/x.md"])

    # {"責務":{"test_prefix_is_not_directory":"接頭辞が同じでも別ディレクトリを対象にしないことを検査する"},
    #  "処理":["tools と toolsx を比べる","toolsx/a.py が tools の対象に含まれないことを確かめる"]}
    def test_prefix_is_not_directory(self) -> None:
        self.assertFalse(pr.is_covered("toolsx/a.py", ["tools"]))
        self.assertTrue(pr.is_covered("tools/a.py", ["tools/"]))


class RepoDryRunTest(unittest.TestCase):
    # {"責務":{"setUp":"一時リポジトリに main と未レビューの変更を作る"},
    #  "処理":["git init して初回commitを作る","対象のファイルと無関係の未追跡ファイルを作る"]}
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="pr_test_")
        self.root = self._tmp.name
        git(self.root, "init", "-q", "-b", "main")
        git(self.root, "config", "user.email", "test@example.invalid")
        git(self.root, "config", "user.name", "test")
        Path(self.root, "tools").mkdir()
        Path(self.root, "tools", "a.py").write_text("a = 1\n", encoding="utf-8")
        git(self.root, "add", "-A")
        git(self.root, "commit", "-q", "-m", "init")
        git(self.root, "switch", "-q", "-c", "claude/issue-test")
        Path(self.root, "tools", "a.py").write_text("a = 2\n", encoding="utf-8")
        Path(self.root, "unrelated.txt").write_text("personal\n", encoding="utf-8")
        self._cwd = os.getcwd()
        os.chdir(self.root)

    # {"責務":{"tearDown":"作業ディレクトリと一時リポジトリを元に戻す"},
    #  "処理":["カレントディレクトリを戻す","一時ディレクトリを削除する"]}
    def tearDown(self) -> None:
        os.chdir(self._cwd)
        self._tmp.cleanup()

    # {"責務":{"test_untracked_blocks":"無関係の未追跡ファイルがあると対象指定があっても停止することを検査する"},
    #  "処理":["dry-run 相当の判定を、対象 tools だけで行う","停止理由に unrelated.txt が含まれることを確かめる"]}
    def test_untracked_blocks_with_include(self) -> None:
        specs, uncovered = pr.plan_commit(pr.changed_paths(), ["tools"])
        self.assertEqual(uncovered, ["unrelated.txt"])
        self.assertEqual(specs, [])

    # {"責務":{"test_dry_run_without_include_does_not_stage":"--include 無しの dry-run が何も stage しないことを検査する"},
    #  "処理":["dry-run の main を実行する","終了コードが1で、index が空のままであることを確かめる"]}
    def test_dry_run_without_include_does_not_stage(self) -> None:
        rc = pr.main(["--dry-run"])
        self.assertEqual(rc, 1)
        self.assertEqual(git(self.root, "diff", "--cached", "--name-only"), "")

    # {"責務":{"test_dry_run_full_include_ok":"全変更を対象にした dry-run が成功することを検査する"},
    #  "処理":["未追跡も含めて対象に指定する","終了コードが0になり、index が変わらないことを確かめる"]}
    def test_dry_run_full_include_ok(self) -> None:
        rc = pr.main(["--dry-run", "--include", "tools", "--include", "unrelated.txt"])
        self.assertEqual(rc, 0)
        self.assertEqual(git(self.root, "diff", "--cached", "--name-only"), "")


if __name__ == "__main__":
    unittest.main()
