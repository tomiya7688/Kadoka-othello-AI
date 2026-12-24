"""relabel CLI のメモリが局面数に比例しないことを確かめる検査（クラウド用。標準ライブラリのみ・外部通信なし）。

使い方: python3 -I tools/relabel_bounded_memory_check.py <relabel_tool> <manifest> <workdir>

検査の流れ（#209 bounded memory）:
  1. 小さい入力（SMALL 局面）と大きい入力（LARGE 局面）を合成し、workdir に作る（リポジトリには入れない）
  2. 同じ予算（選択 10 件）で、それぞれ別の子プロセスとして CLI を実行し、子の最大常駐メモリ（ru_maxrss）を測る
  3. 大きい入力の最大メモリが小さい入力より MAX_GROWTH_KB を超えて多ければ失敗する
     （局面数に比例してメモリが増えると、LARGE - SMALL の差が数十MBになる。入力を1件ずつ読めていれば差は小さい）
  4. 両方とも選択件数と記録件数が一致すること（小さい入力と大きい入力で同じ予算の結果になる）
  5. 各実行の経過時間と、1秒あたりの入力局面数（スループットの参考値）を表示する。合否には使わない
"""

import os
import sys
import json
import time

SMALL = 500
LARGE = 20000
MAX_GROWTH_KB = 8 * 1024
BUDGET_POSITIONS = "10"
ALPHABET = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"
CELLS = [0] * 36
for index, value in [(14, 2), (15, 1), (20, 1), (21, 2)]:
    CELLS[index] = value


def game_id(number):
    """連番から26文字の game_id を作る（Crockford 風の文字だけを使う）。"""
    text = ""
    for _ in range(26):
        text = ALPHABET[number % 32] + text
        number //= 32
    return text


def write_inputs(directory, count):
    """count 局面の BoardState・confidence・空の GameAux を directory に書く。"""
    os.makedirs(directory, exist_ok=True)
    board_path = os.path.join(directory, "board_state.jsonl")
    confidence_path = os.path.join(directory, "confidence.jsonl")
    aux_path = os.path.join(directory, "game_aux.jsonl")
    with open(board_path, "w", encoding="utf-8") as board, \
            open(confidence_path, "w", encoding="utf-8") as confidence, \
            open(aux_path, "w", encoding="utf-8") as aux:
        for number in range(count):
            game = game_id(number)
            board.write(json.dumps({
                "schema": "kadoka.board_state", "version": 1,
                "game_id": game, "ply": 0, "board_size": 6,
                "cells": CELLS, "side_to_move": "black",
                "time": {"black_remaining_ms": None,
                         "white_remaining_ms": None,
                         "move_limit_ms": None},
            }) + "\n")
            confidence.write(json.dumps({
                "format": "kadoka.confidence_sample.v1",
                "game_id": game, "ply": 0, "board_size": 6,
                "factors": {
                    "source_rating_deviation": 300 + (number % 7) * 10,
                    "multi_ai_move_disagreement": (number % 3) * 0.5,
                    "top_candidate_gap": 0.01 * (number % 11),
                    "empty_count": 32,
                },
            }) + "\n")
    return board_path, confidence_path, aux_path


def run_measured(tool, manifest, directory, out_path, stdout_path):
    """CLI を子プロセスとして1回実行し、(終了コード, 最大常駐メモリKB, 標準出力) を返す。"""
    board_path = os.path.join(directory, "board_state.jsonl")
    confidence_path = os.path.join(directory, "confidence.jsonl")
    aux_path = os.path.join(directory, "game_aux.jsonl")
    argv = [tool, board_path, aux_path, confidence_path, out_path,
            "-", BUDGET_POSITIONS, "1000000", "1000000", "100000000",
            "all", "8", "12345", manifest + ",1700,60,777,smoke"]
    started = time.monotonic()
    pid = os.fork()
    if pid == 0:
        # 子プロセス: 標準出力をファイルへ向けて CLI を置き換える
        fd = os.open(stdout_path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC)
        os.dup2(fd, 1)
        os.execv(tool, argv)
    _, status, usage = os.wait4(pid, 0)
    with open(stdout_path, encoding="utf-8") as stdout_file:
        text = stdout_file.read()
    elapsed = time.monotonic() - started
    code = os.waitstatus_to_exitcode(status)
    return code, usage.ru_maxrss, text, elapsed


def summarize(text):
    """標準出力の matched_inputs・selected_positions・records を取り出す。"""
    fields = {}
    for token in text.split():
        if "=" in token:
            key, value = token.split("=", 1)
            fields[key] = value
    return (fields.get("selected_positions"), fields.get("records"))


def main(argv):
    if len(argv) != 4:
        print(__doc__)
        return 2
    tool, manifest, workdir = argv[1], argv[2], argv[3]
    os.makedirs(workdir, exist_ok=True)

    results = {}
    for label, count in (("small", SMALL), ("large", LARGE)):
        directory = os.path.join(workdir, label)
        write_inputs(directory, count)
        out_path = os.path.join(directory, "out.jsonl")
        stdout_path = os.path.join(directory, "stdout.txt")
        code, rss_kb, text, elapsed = run_measured(
            tool, manifest, directory, out_path, stdout_path)
        if code != 0:
            print(f"{label}: CLI が失敗しました（終了コード {code}）")
            return 1
        results[label] = (rss_kb, summarize(text))
        # スループットは参考値（計測のみ。合否の閾値には使わない）
        print(f"{label}: positions={count} maxrss_kb={rss_kb} "
              f"elapsed_s={elapsed:.2f} positions_per_s={count / elapsed:.0f} "
              f"{summarize(text)}")

    small_kb, small_summary = results["small"]
    large_kb, large_summary = results["large"]
    growth = large_kb - small_kb
    if small_summary != large_summary:
        print("選択件数・記録件数が入力の大きさで変わりました")
        return 1
    if growth > MAX_GROWTH_KB:
        print(f"メモリが局面数に比例して増えています: 増分 {growth} KB（上限 {MAX_GROWTH_KB} KB）")
        return 1
    print(f"OK: メモリの増分 {growth} KB（{LARGE - SMALL} 局面の増加に対して、上限 {MAX_GROWTH_KB} KB）")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
