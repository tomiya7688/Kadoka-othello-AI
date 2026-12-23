#!/usr/bin/env python3
"""2 つのテキストファイルを比べ、違う時は差分を標準エラーに出して終了コード 1 にする。

使い方: python3 -I tools/compare_text_files.py <actual> <expected>

CMake の compare_files は差分を出さないため、Windows の CI で何が違うかを残すために使う（#502）。
"""

import difflib
import sys

# 差分の行数の上限。固定 fixture は数 KB なので、全件出しても CI ログが読める範囲に収まる
MAX_DIFF_LINES = 200


# 2 つのファイルを行単位で比べ、違う時は unified diff を標準エラーに出す
# 引数: actual と expected の path。戻り値: 同じなら 0、違えば 1
def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: compare_text_files.py <actual> <expected>\n")
        return 2
    with open(argv[1], encoding="utf-8") as handle:
        actual = handle.read().splitlines(keepends=True)
    with open(argv[2], encoding="utf-8") as handle:
        expected = handle.read().splitlines(keepends=True)
    if actual == expected:
        return 0
    diff = list(difflib.unified_diff(expected, actual, "expected", "actual"))
    for line in diff[:MAX_DIFF_LINES]:
        sys.stderr.write(line if line.endswith("\n") else line + "\n")
    if len(diff) > MAX_DIFF_LINES:
        sys.stderr.write(f"... 差分の残り {len(diff) - MAX_DIFF_LINES} 行は省略\n")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
