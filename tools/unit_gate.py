"""作業単位の検証ゲート。ビルド・テスト・文書・リンク・個人情報・差分量を1コマンドで確かめる。

使い方: python3 tools/unit_gate.py [--base origin/main] [--guide-lines 5000]
差分行数は目安との比較を表示するだけで、ゲートは止めない。
終了コードは 0（全部通過）か 1（どれか失敗）。
"""
from __future__ import annotations

import argparse
import glob
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EMAIL = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}")
ALLOWED_EMAILS = {"noreply@anthropic.com"}
LOCAL_PATH = re.compile(r"(/home/[^/\s]+/|[A-Za-z]:\\Users\\|/root/)")


def run(name: str, args: list[str]) -> bool:
    """コマンドを実行し、結果を1行で表示する。"""
    proc = subprocess.run(args, cwd=ROOT, capture_output=True, text=True)
    ok = proc.returncode == 0
    print(f"[{'OK' if ok else 'NG'}] {name}")
    if not ok:
        tail = (proc.stdout + proc.stderr).strip().splitlines()[-15:]
        print("\n".join("    " + line for line in tail))
    return ok


def diff_lines(base: str) -> tuple[int, str, str]:
    """base から HEAD までの追加・削除行数と、追加された行を返す。"""
    stat = subprocess.run(
        ["git", "diff", "--numstat", f"{base}...HEAD"],
        cwd=ROOT, capture_output=True, text=True, check=True,
    ).stdout
    changed = 0
    for line in stat.splitlines():
        if line.endswith("\ttools/unit_gate.py"):
            continue
        added, removed, _ = line.split("\t", 2)
        if added.isdigit():
            changed += int(added) + int(removed)
    added_text = subprocess.run(
        ["git", "diff", "--unified=0", f"{base}...HEAD", "--", ".", ":!tools/unit_gate.py"],
        cwd=ROOT, capture_output=True, text=True, check=True,
    ).stdout
    return changed, "\n".join(l[1:] for l in added_text.splitlines() if l.startswith("+") and not l.startswith("+++")), stat


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--base", default="origin/main")
    parser.add_argument("--guide-lines", type=int, default=5000)
    args = parser.parse_args()

    results = []
    results.append(run("build", ["cmake", "--build", "build", "-j8"]))
    results.append(run("ctest", ["ctest", "--test-dir", "build", "-j8", "--output-on-failure"]))
    results.append(run("docs", ["python3", "tools/check_docs.py", "doc"]))
    docs = sorted(glob.glob(str(ROOT / "doc" / "*.md")))
    results.append(run("links", ["python3", "tools/check_links.py", *docs]))
    results.append(run("layers", ["python3", "tools/check_layers.py"]))

    changed, added, stat = diff_lines(args.base)
    # 目安との比較は表示のみ。目安に届かなくてもゲートは止めない
    note = "目安に届いています" if changed >= args.guide_lines else "目安に届いていません（止めません）"
    print(f"[INFO] diff size: {changed} lines / 目安 {args.guide_lines} 行: {note} (base {args.base})")

    # 個人のアドレスではない定型（コミットの Co-Authored-By など）は除く
    leaks = [m.group(0) for m in EMAIL.finditer(added) if m.group(0) not in ALLOWED_EMAILS]
    leaks += [m.group(0) for m in LOCAL_PATH.finditer(added)]
    leak_ok = not leaks
    print(f"[{'OK' if leak_ok else 'NG'}] personal info in added lines: {sorted(set(leaks)) or 'none'}")
    results.append(leak_ok)

    all_ok = all(results)
    print("GATE: PASS" if all_ok else "GATE: FAIL")
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
