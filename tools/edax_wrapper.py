"""Edax のテキスト UI を、外部 engine の枠（kadoka.external_engine.v1）の入出力に変換するラッパー（#204）。

使い方: python3 -I tools/edax_wrapper.py <edax 実行ファイル> <入力ファイル>
- 入力は1行1局面。形式は「盤面（行優先の64文字、X は黒・O は白・. は空）、空白、手番（X か O）」。
- 出力は入力と同じ行数で、各行は「row col score」（0 始まり）。手は Edax の hint 1 の最善手。
- Edax は 8x8 専用。6x6・10x10 の盤は拒否する（8x8 として読ませると誤った手を返すため）。
- Edax の本体・評価データ（eval.dat）はリポジトリに入れない。実行ファイルは作業用フォルダに置く。
- 探索の深さは環境変数 EDAX_LEVEL（既定 4）で決める。定跡は使わない（-book-usage off）。
"""

import os
import re
import subprocess
import sys

LEVEL = os.environ.get("EDAX_LEVEL", "4")
# hint の深さの行。例: "    4   -04        0:00.000           341            E3 d3"（符号は + も - もある）
DEPTH_LINE = re.compile(r"^\s*(\d+)\s+([+-]?\d+)\s+\d+:\d+\.\d+\s+\d+\s+(?:\d+\s+)?([A-Ha-h][1-8])\b")


def edax_move_to_position(token):
    """Edax の表記（列 A〜H、行 1〜8）を (row, col)（0 始まり、row が行）にする。"""
    col = ord(token[0].lower()) - ord("a")
    row = int(token[1]) - 1
    return row, col


def solve_one(edax, board_text, side_text):
    """1局面を Edax に渡し、最善手と評価値を返す。手の行が無ければ例外にする。"""
    commands = f"setboard {board_text} {side_text}\nhint 1\nexit\n"
    done = subprocess.run(
        [edax, "-book-usage", "off", "-level", LEVEL],
        input=commands,
        capture_output=True,
        text=True,
        cwd=os.path.dirname(edax),  # Edax は実行ファイルのあるフォルダの data/eval.dat を読む
        timeout=600,
        check=False,
    )
    best = None
    for line in done.stdout.splitlines():
        match = DEPTH_LINE.match(line)
        if match:
            best = (match.group(3), int(match.group(2)))
    if best is None:
        raise SystemExit("edax hint line not found")
    return best


def main():
    """入力の各局面を Edax で読み、出力の行を標準出力へ書く。"""
    if len(sys.argv) != 3:
        raise SystemExit("usage: edax_wrapper.py <edax-binary> <input-file>")
    edax = os.path.abspath(sys.argv[1])
    out_lines = []
    with open(sys.argv[2], encoding="utf-8") as handle:
        for raw in handle:
            text = raw.strip()
            if not text:
                continue
            board_text, side_text = text.split(" ")
            if len(board_text) != 64:
                sys.stderr.write(f"edax supports only 8x8 boards (got {len(board_text)} cells)\n")
                sys.exit(2)
            token, score = solve_one(edax, board_text, side_text)
            row, col = edax_move_to_position(token)
            out_lines.append(f"{row} {col} {score}")
    sys.stdout.write("\n".join(out_lines) + "\n")


if __name__ == "__main__":
    main()
