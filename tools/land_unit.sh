#!/usr/bin/env bash
# 作業単位を着地させる: ゲート通過 → 作業ブランチへ push → main へ fast-forward。
# 強制 push はしない。main が先に進んでいて fast-forward できない時は止まる。
set -euo pipefail
cd "$(dirname "$0")/.."

branch="$(git rev-parse --abbrev-ref HEAD)"
if [ "$branch" = "main" ]; then
    echo "main 上では着地しない。作業ブランチで実行する" >&2
    exit 1
fi

python3 tools/unit_gate.py

git push -u origin "$branch"
git fetch origin main
if ! git merge-base --is-ancestor origin/main HEAD; then
    echo "main が先に進んでいる。origin/main を取り込み、ゲートを再実行してから再度着地する" >&2
    exit 1
fi
git push origin HEAD:refs/heads/main
git fetch origin main -q
echo "landed: $(git rev-parse --short origin/main)"
