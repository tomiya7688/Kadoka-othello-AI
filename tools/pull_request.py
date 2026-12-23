from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

REPO = "tomiya7688/Kadoka-othello-AI"
BASE = "main"
NEXT_ISSUE = Path(".codex") / "next_issue.md"


# {"責務":{"run":"gitなどの外部コマンドを実行し、結果を返す"},
#  "処理":["文字列としてsubprocessを実行する","check=Trueなら失敗時に出力を表示して例外にする"],
#  "引数":{"args":"実行するコマンドと引数","check":"失敗を例外にするか","cwd":"実行ディレクトリ（省略時は現在のディレクトリ）"},
#  "戻り値":{"cp":"subprocess.CompletedProcess（stdoutとstderrは文字列）"},
#  "副作用":"標準エラーへ失敗時の出力を書く",
#  "エラー":"check=Trueかつ終了コードが0以外なら CalledProcessError"}
def run(args: list[str], check: bool = True, cwd: str | None = None) -> subprocess.CompletedProcess[str]:
    cp = subprocess.run(args, text=True, capture_output=True, encoding="utf-8", cwd=cwd)
    if check and cp.returncode:
        sys.stderr.write(cp.stdout)
        sys.stderr.write(cp.stderr)
        raise subprocess.CalledProcessError(cp.returncode, args)
    return cp


# {"責務":{"issue_number":"次の作業Issue番号を .codex/next_issue.md から読む"},
#  "処理":["ファイルが無ければ None を返す","「Issue: #番号」を検索する"],
#  "戻り値":{"number":"Issue番号の文字列。見つからなければ None"}}
def issue_number() -> str | None:
    if not NEXT_ISSUE.exists():
        return None
    m = re.search(r"Issue:\s+#(\d+)", NEXT_ISSUE.read_text(encoding="utf-8"))
    return m.group(1) if m else None


# {"責務":{"issue_title":"次の作業Issueのタイトルを .codex/next_issue.md から読む"},
#  "処理":["ファイルが無ければ None を返す","「Issue: #番号 — タイトル」を検索する"],
#  "戻り値":{"title":"タイトル。見つからなければ None"}}
def issue_title() -> str | None:
    if not NEXT_ISSUE.exists():
        return None
    m = re.search(r"Issue:\s+#\d+\s+[—-]\s+(.+)", NEXT_ISSUE.read_text(encoding="utf-8"))
    return m.group(1).strip() if m else None


# {"責務":{"parse_porcelain_z":"git status --porcelain -z の出力から変更パスの一覧を作る"},
#  "処理":["NUL区切りで読む","XY の2文字とパスを分ける",
#          "リネーム・コピー（R/C）は次の要素を元のパスとして追加する",
#          "パスを POSIX 形式の文字列にする"],
#  "引数":{"output":"git status --porcelain -z の標準出力"},
#  "戻り値":{"paths":"変更された（新旧両方の）パスの一覧。出現順"}}
def parse_porcelain_z(output: str) -> list[str]:
    items = [x for x in output.split("\0") if x]
    paths: list[str] = []
    i = 0
    while i < len(items):
        entry = items[i]
        code, path = entry[:2], entry[3:]
        paths.append(path)
        if code[0] in "RC" and i + 1 < len(items):
            i += 1
            paths.append(items[i])  # 元のパス（リネーム・コピー元）
        i += 1
    return paths


# {"責務":{"is_covered":"変更パスが明示された対象（--include）に含まれるかを判定する"},
#  "処理":["完全一致なら含む","対象がディレクトリ指定（末尾/なし）なら、その配下のパスも含む"],
#  "引数":{"path":"変更パス","includes":"明示された対象パスの一覧"},
#  "戻り値":{"covered":"含まれるなら True"}}
def is_covered(path: str, includes: list[str]) -> bool:
    for inc in includes:
        base = inc.rstrip("/")
        if path == base or path.startswith(base + "/"):
            return True
    return False


# {"責務":{"plan_commit":"commitへ入れてよい変更かを、明示された対象だけで判定する"},
#  "処理":["変更がなければ空の計画を返す","明示された対象に含まれない変更が1つでもあれば停止理由を返す",
#          "全て含まれる時だけ、対象の指定を commit 用の pathspec として返す"],
#  "引数":{"changed":"変更パスの一覧（parse_porcelain_z の結果）","includes":"--include で明示された対象パス"},
#  "戻り値":{"specs":"git add に渡す pathspec の一覧","uncovered":"対象外の変更パス（停止理由）"}}
def plan_commit(changed: list[str], includes: list[str]) -> tuple[list[str], list[str]]:
    uncovered = sorted({p for p in changed if not is_covered(p, includes)})
    if uncovered:
        return [], uncovered
    return list(includes) if changed else [], []


# {"責務":{"print_uncovered":"対象外の変更を利用者に示し、選択手順を案内する"},
#  "処理":["対象外のパスを1行ずつ表示する","--include での指定方法と、作業ツリーを整える方法を表示する"],
#  "引数":{"uncovered":"対象外の変更パス"},
#  "副作用":"標準エラーへ書く",
#  "戻り値":{"なし":"表示のみ"}}
def print_uncovered(uncovered: list[str]) -> None:
    sys.stderr.write("ERROR: 対象外の変更があるため停止しました（自動commitはしません）。\n")
    for p in uncovered:
        sys.stderr.write(f"  - {p}\n")
    sys.stderr.write(
        "対処: commitに含めるファイルを --include PATH で1つずつ明示してください"
        "（ディレクトリ指定可・複数回指定可）。含めたくない変更は、commitせず退避または削除してから再実行します。\n"
    )


# {"責務":{"changed_paths":"現在の作業ツリーの変更パスを取得する"},
#  "処理":["git status --porcelain -z --untracked-files=all を実行する","parse_porcelain_z で解釈する"],
#  "引数":{"cwd":"対象のリポジトリ（省略時は現在のディレクトリ）"},
#  "戻り値":{"paths":"変更された（未追跡を含む）パスの一覧"}}
def changed_paths(cwd: str | None = None) -> list[str]:
    out = run(["git", "status", "--porcelain", "-z", "--untracked-files=all"], cwd=cwd).stdout
    return parse_porcelain_z(out)


# {"責務":{"parse_args":"コマンドライン引数を読む"},
#  "処理":["--include を複数回受け付ける","--dry-run を受け付ける（commit・push・PR作成をしない）"],
#  "戻り値":{"args":"解析結果（include: 対象パスの一覧、dry_run: 真偽）"}}
def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="PR workflow（未レビューの作業ツリーは自動commitしない）")
    parser.add_argument("--include", action="append", default=[], metavar="PATH",
                        help="commitに含める変更のパス（ファイルまたはディレクトリ）。複数回指定可")
    parser.add_argument("--dry-run", action="store_true",
                        help="対象の判定と表示だけ行う（build・commit・push・PR作成はしない）")
    return parser.parse_args(argv)


# {"責務":{"main":"PR workflowを順に実行する"},
#  "処理":["対象の判定（dry-runならここで終了）","build.bat を実行","変更を --include の対象だけ stage して commit",
#          "commit 対象と PR diff を表示してから push","PR を作成する（既存PRがあればその URL を表示）"],
#  "引数":{"argv":"コマンドライン引数（省略時は sys.argv）"},
#  "戻り値":{"code":"終了コード（成功0・失敗1）"},
#  "副作用":"git commit・push・gh pr create を行う（dry-run時を除く）",
#  "エラー":"対象外の変更がある場合は停止する"}
def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    try:
        run(["git", "rev-parse", "--show-toplevel"])
        num = issue_number()
        title = issue_title()
        branch = run(["git", "branch", "--show-current"]).stdout.strip()

        if branch == BASE:
            if not num:
                sys.exit("ERROR: On main and no .codex/next_issue.md issue number was found. Run next_issue.bat first.")
            branch = f"codex/issue-{num}"
            if not args.dry_run:
                run(["git", "switch", "-c", branch])

        if args.dry_run:
            print("[dry-run] commit対象の判定のみ行います。")
            specs, uncovered = plan_commit(changed_paths(), args.include)
            if uncovered:
                print_uncovered(uncovered)
                return 1
            print("[dry-run] commit対象: " + (", ".join(specs) if specs else "（変更なし。既存のcommitを使用）"))
            return 0

        print("[1/5] Building and running CTest via build.bat...")
        cp = subprocess.run(["cmd", "/c", "build.bat"])
        if cp.returncode:
            sys.exit("ERROR: build.bat failed. PR was not created.")

        specs, uncovered = plan_commit(changed_paths(), args.include)
        if uncovered:
            print_uncovered(uncovered)
            return 1
        if specs:
            print("[2/5] Committing explicitly selected changes...")
            run(["git", "add", "-A", "--", *specs])
            staged = run(["git", "diff", "--cached", "--name-only"]).stdout.splitlines()
            if not staged:
                sys.exit("ERROR: --include に一致する変更がありません。commitする内容がありません。")
            print("  commit対象:")
            for f in staged:
                print(f"    - {f}")
            message = f"Resolve issue #{num}" if num else "Prepare tested changes"
            run(["git", "commit", "-m", message])
        else:
            print("[2/5] Working tree is clean; using existing commits.")

        print("[3/5] Collecting compact change summary...")
        files = run(["git", "diff", "--name-only", f"{BASE}...HEAD"]).stdout.splitlines()
        shortstat = run(["git", "diff", "--shortstat", f"{BASE}...HEAD"]).stdout.strip() or "No diff stat available."
        commits = run(["git", "log", "--oneline", f"{BASE}..HEAD"]).stdout.splitlines()
        if not files and not commits:
            sys.exit("ERROR: No changes relative to main.")
        print(f"  PR diff: {shortstat}")
        for f in files:
            print(f"    - {f}")

        print("[4/5] Pushing branch...")
        run(["git", "push", "-u", "origin", branch])

        pr_title = title or (commits[0].split(" ", 1)[1] if commits and " " in commits[0] else "Update")
        body_lines = [
            "## Summary",
            shortstat,
            "",
            "## Changed files",
            *[f"- `{x}`" for x in files[:40]],
            "",
            "## Validation",
            "- `build.bat` passed (CMake build + CTest)",
        ]
        if len(files) > 40:
            body_lines.append(f"- {len(files) - 40} additional changed files omitted from this compact summary")
        if num:
            body_lines.extend(["", f"Closes #{num}"])

        print("[5/5] Creating pull request...")
        existing = run(["gh", "pr", "view", branch, "--repo", REPO, "--json", "url", "--jq", ".url"], check=False)
        if existing.returncode == 0 and existing.stdout.strip():
            print(existing.stdout.strip())
            return 0
        cp = run(["gh", "pr", "create", "--repo", REPO, "--base", BASE, "--head", branch,
                  "--title", pr_title, "--body", "\n".join(body_lines)])
        print(cp.stdout.strip())
        return 0
    except FileNotFoundError as exc:
        sys.exit(f"ERROR: Required command was not found: {exc.filename}")
    except subprocess.CalledProcessError:
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
