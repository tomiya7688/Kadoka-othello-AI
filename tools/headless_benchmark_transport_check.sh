#!/bin/sh
# Headless benchmark で legacy_oneshot と persistent の両方の外部 AI を計測できることを確かめる（#148）。
#
# 使い方: headless_benchmark_transport_check.sh <kadoka_headless_benchmark> <kadoka_external_ai_session_helper>
#
# 処理:
#   - kadoka_external_ai_session_helper を legacy_oneshot の外部 AI として使う（--kadoka-input の盤面から合法手を返す）
#   - 同じ helper を persistent の外部 AI として使う（stdin/stdout で合法手を返す）
#   - 両方の manifest で 1 局ずつ計測し、1 手あたりの時間と invalid の件数の出力形式を検査する
# 検査しないもの: 時間の値（環境依存のため期待値にしない）
# 終了コード: 0 = すべての検査が通った、1 = 検査が失敗した、2 = 引数が正しくない

set -eu

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <kadoka_headless_benchmark> <kadoka_external_ai_session_helper>" >&2
    exit 2
fi
bench="$1"
helper="$2"

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# legacy_oneshot の manifest
cat > "$work/legacy.json" <<EOF
{
  "id": "kadoka.check_legacy",
  "name": "Check Legacy",
  "version": "0.1.0",
  "protocol_version": 1,
  "board_sizes": [8],
  "interface": "external_process",
  "entry": "$helper",
  "transport": "legacy_oneshot"
}
EOF

# persistent の manifest（helper は合法手を返す）
cat > "$work/persistent.json" <<EOF
{
  "id": "kadoka.check_persistent",
  "name": "Check Persistent",
  "version": "0.1.0",
  "protocol_version": 2,
  "board_sizes": [8],
  "interface": "external_process",
  "entry": "$helper",
  "transport": "persistent",
  "timeout_ms": 5000
}
EOF

# 出力ファイルの1行を検査する。見つからない時は出力全体を表示して失敗する
check_line() {
    if ! grep -Eq "$2" "$1"; then
        echo "FAIL: $3 (pattern: $2)" >&2
        cat "$1" >&2
        exit 1
    fi
}

# 1 transport 分の計測を実行し、出力の形式と件数を検査する（helper は合法手だけを返すので invalid は 0 件）
#   $1 = manifest, $2 = 出力ファイル, $3 = 名前
run_and_check() {
    "$bench" 1 8 "$1" "$1" 7 > "$2"
    check_line "$2" '^ai_calls=[1-9][0-9]*$' "$3: 思考の呼び出しが 1 回以上ある"
    check_line "$2" '^average_think_us=[0-9.eE+-]+$' "$3: 1 手あたりの時間が出る"
    check_line "$2" '^max_think_us=[0-9.eE+-]+$' "$3: 最大の時間が出る"
    check_line "$2" '^invalid_attempts=[0-9]+$' "$3: invalid の件数が出る"
    check_line "$2" '^turns_with_invalid_attempts=[0-9]+$' "$3: invalid を含む手番の件数が出る"
    check_line "$2" '^average_invalid_per_turn=[0-9.eE+-]+$' "$3: 1 手あたりの invalid の件数が出る"
    check_line "$2" '^max_invalid_per_turn=[0-9]+$' "$3: 1 手の invalid の最大件数が出る"
    check_line "$2" '^invalid_histogram=(none|[0-9]+:[0-9]+(,[0-9]+:[0-9]+)*)$' "$3: invalid のヒストグラムが出る"
    check_line "$2" '^invalid_attempts=0$' "$3: 合法手だけを返すので invalid は 0 件"
}

run_and_check "$work/legacy.json" "$work/legacy.out" "legacy_oneshot"
run_and_check "$work/persistent.json" "$work/persistent.out" "persistent"

echo "headless benchmark transport check: OK (legacy_oneshot, persistent)"
