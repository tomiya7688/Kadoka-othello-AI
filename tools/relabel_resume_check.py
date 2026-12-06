"""relabel の中断再開の回帰検査（クラウド用。標準ライブラリのみ・外部通信なし）。

使い方: python3 -I tools/relabel_resume_check.py <relabel_tool> <board> <aux> <confidence> <workdir> <manifest_a> <manifest_b> [--teacher-plan=<level>]

省略可能な --teacher-plan= を付けると、計画（teacher_plan）つきで同じ検査を行う（#205）。

検査の流れ（#209）:
  1. checkpoint なしで2 engine を1回で実行し、基準の出力を作る
  2. 同じ入力で checkpoint を付け、engine 呼び出し上限を1にして途中で止める（1 engine だけ完了）
  3. 同じ checkpoint で再開し、残りの engine だけを実行する
  4. 再開後の出力が基準と一致すること（elapsed_ms の値だけ無視する）。engine ごとに1件ずつ、重複なし

基準の記録が2 engine を持たない時は、検査が空振りになるため失敗にする。
"""

import os
import re
import shutil
import subprocess
import sys


def run_tool(tool, args):
    """relabel ツールを1回実行し、標準出力を返す。失敗（終了コードが0以外）は例外にする。"""
    completed = subprocess.run(
        [tool] + args,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        universal_newlines=True,
    )
    if completed.returncode != 0:
        raise SystemExit(
            "relabel ツールが失敗しました: " + completed.stderr.strip()
        )
    return completed.stdout


def normalize(text):
    """実行時間の計測値だけを固定値に置き換える。それ以外は1バイトも変えない。"""
    return re.sub(r'"elapsed_ms":[^,}]*', '"elapsed_ms":0', text)


def common_args(board, aux, confidence, output, manifests, checkpoint, engine_calls, teacher_plan):
    """両方の run で同じにする引数を組み立てる。engine 呼び出し上限だけを変える。"""
    args = [
        board, aux, confidence, output,
        "sample-raw", "1", str(engine_calls), "1000", "10000", "all", "8", "12345",
    ] + manifests
    if checkpoint is not None:
        args.append("--checkpoint=" + checkpoint)
    if teacher_plan is not None:
        args.append(teacher_plan)
    return args


def main(argv):
    if len(argv) not in (8, 9):
        print(__doc__)
        return 2
    tool, board, aux, confidence, workdir, manifest_a, manifest_b = argv[1:8]
    teacher_plan = argv[8] if len(argv) == 9 else None
    if teacher_plan is not None and not teacher_plan.startswith("--teacher-plan="):
        print("省略可能な引数は --teacher-plan= で始まること: " + teacher_plan)
        return 2
    manifests = [
        manifest_a + ",1700,60,777,smoke",
        manifest_b,
    ]
    if os.path.isdir(workdir):
        shutil.rmtree(workdir)
    os.makedirs(workdir)

    fresh_out = os.path.join(workdir, "fresh.jsonl")
    run_tool(tool, common_args(board, aux, confidence, fresh_out, manifests, None, 2, teacher_plan))
    with open(fresh_out, encoding="utf-8") as handle:
        fresh = normalize(handle.read())
    engine_count = fresh.count('"model_id":')
    if engine_count != 2:
        print("基準の記録の engine 数が 2 ではありません: " + str(engine_count))
        return 1

    checkpoint = os.path.join(workdir, "checkpoint.json")
    partial_out = os.path.join(workdir, "partial.jsonl")
    run_tool(tool, common_args(board, aux, confidence, partial_out, manifests, checkpoint, 1, teacher_plan))

    resumed_out = os.path.join(workdir, "resumed.jsonl")
    resumed_log = run_tool(tool, common_args(board, aux, confidence, resumed_out, manifests, checkpoint, 1, teacher_plan))
    if "checkpoint_status=resumed" not in resumed_log:
        print("再開の run が checkpoint を使っていません:\n" + resumed_log)
        return 1
    with open(resumed_out, encoding="utf-8") as handle:
        resumed = normalize(handle.read())

    if resumed != fresh:
        print("再開後の記録が、最初から一度だけ実行した記録と一致しません")
        print("--- fresh ---")
        print(fresh)
        print("--- resumed ---")
        print(resumed)
        return 1
    print("resume equivalence OK: engines=" + str(engine_count))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
