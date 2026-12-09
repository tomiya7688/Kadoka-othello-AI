"""依存の向きを検査する（#396）。

基盤の契約（成果物の同一性・登録簿・設定など）は、学習・リーグ・adapter の層に依存してはならない。
使い方: python3 tools/check_layers.py
違反が1つでもあれば終了コード 1 を返し、違反の一覧を表示する。
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
INCLUDE = re.compile(r'#include\s+"([^"]+)"')

# 基盤の契約。ここに書いたファイルは、下の禁止した層のヘッダを include しない
FOUNDATION = [
    "src/kadoka_othello/artifact_envelope.hpp",
    "src/kadoka_othello/artifact_fingerprint.hpp",
    "src/kadoka_othello/artifact_registry.hpp",
    "src/kadoka_othello/input_contract.hpp",
    "src/kadoka_othello/move_encoding.hpp",
    "src/kadoka_othello/metric_registry.hpp",
    "src/kadoka_othello/config_layers.hpp",
    "src/kadoka_othello/ai_instance_lifecycle.hpp",
    "src/kadoka_othello/promotion_transaction.hpp",
    "src/kadoka_othello/artifact_generation.hpp",
    "src/kadoka_othello/seed_context.hpp",
    "src/kadoka_othello/position_identity.hpp",
]

# 基盤が依存してはならない層（学習・リーグ・adapter・モデル記録）
FORBIDDEN_PREFIXES = (
    "simple_learning/",
    "kadoka_othello/league",
    "kadoka_othello/model_data",
    "kadoka_othello/artifact_adapters",
    "kadoka_othello/package",
)


def violations() -> list[str]:
    """基盤のヘッダが禁止した層を include している箇所を返す。"""
    found: list[str] = []
    for rel in FOUNDATION:
        path = ROOT / rel
        if not path.exists():
            found.append(f"{rel}: 基盤のヘッダが無い")
            continue
        for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
            match = INCLUDE.search(line)
            if not match:
                continue
            target = match.group(1)
            if target.startswith(FORBIDDEN_PREFIXES):
                found.append(f"{rel}:{number}: 禁止した層への依存 {target}")
    return found


def main() -> int:
    """違反を表示し、無ければ成功にする。"""
    problems = violations()
    for problem in problems:
        print(problem)
    print("layers: OK" if not problems else f"layers: {len(problems)} 件の違反")
    return 0 if not problems else 1


if __name__ == "__main__":
    sys.exit(main())
