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


# League は Dataset を直接参照しない（mutable な Dataset との直結を禁止する・#396）
LEAGUE_FORBIDDEN_PREFIXES = (
    "kadoka_othello/dataset_pool",
    "kadoka_othello/relabel",
)


def header_graph() -> dict[str, list[str]]:
    """src/ 以下のヘッダの include 関係を、src からの相対パスで返す。"""
    graph: dict[str, list[str]] = {}
    for header in (ROOT / "src").rglob("*.hpp"):
        key = str(header.relative_to(ROOT / "src"))
        deps: list[str] = []
        for match in INCLUDE.finditer(header.read_text(encoding="utf-8")):
            target = ROOT / "src" / match.group(1)
            if target.suffix == ".hpp" and target.exists():
                deps.append(str(target.relative_to(ROOT / "src")))
        graph[key] = deps
    return graph


def find_cycles(graph: dict[str, list[str]]) -> list[list[str]]:
    """include の循環を返す（DFS の後退辺）。"""
    state: dict[str, int] = {}
    cycles: list[list[str]] = []

    def visit(node: str, stack: list[str]) -> None:
        state[node] = 1
        stack.append(node)
        for dep in graph.get(node, []):
            if state.get(dep) == 1:
                cycles.append(stack[stack.index(dep):] + [dep])
            elif dep not in state:
                visit(dep, stack)
        stack.pop()
        state[node] = 2

    for node in graph:
        if node not in state:
            visit(node, [])
    return cycles


def violations() -> list[str]:
    """基盤のヘッダが禁止した層を include している箇所を返す。"""
    found: list[str] = []
    for header in sorted((ROOT / "src" / "kadoka_othello").glob("league*.hpp")):
        rel = str(header.relative_to(ROOT))
        for number, line in enumerate(header.read_text(encoding="utf-8").splitlines(), start=1):
            match = INCLUDE.search(line)
            if match and match.group(1).startswith(LEAGUE_FORBIDDEN_PREFIXES):
                found.append(f"{rel}:{number}: League が Dataset 層に依存 {match.group(1)}")
    for cycle in find_cycles(header_graph()):
        found.append("include の循環: " + " -> ".join(cycle))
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


MATRIX_BEGIN = "<!-- layers-matrix:begin -->"
MATRIX_END = "<!-- layers-matrix:end -->"


def matrix_markdown() -> str:
    """依存の規則を Markdown の表にする（doc/architecture.md の表と同期する・#396）。"""
    rows = ["| 対象 | 禁止する依存 |", "| --- | --- |"]
    rows.append(f"| 基盤のヘッダ（{len(FOUNDATION)} 個） | {', '.join('`' + p + '`' for p in FORBIDDEN_PREFIXES)} |")
    rows.append("| League のヘッダ | `kadoka_othello/dataset_pool`・`kadoka_othello/relabel` |")
    rows.append("| src/kadoka_othello のヘッダ全体 | include の循環 |")
    return "\n".join(rows)


def check_doc_in_sync() -> list[str]:
    """doc/architecture.md の表が、規則から生成した表と一致するかを確かめる。"""
    text = (ROOT / "doc" / "architecture.md").read_text(encoding="utf-8")
    if MATRIX_BEGIN not in text or MATRIX_END not in text:
        return ["doc/architecture.md に依存の表の目印が無い"]
    current = text.split(MATRIX_BEGIN, 1)[1].split(MATRIX_END, 1)[0].strip()
    return [] if current == matrix_markdown() else ["doc/architecture.md の依存の表が規則と一致しない（--write-doc で更新）"]


def main() -> int:
    """違反を表示し、無ければ成功にする。--matrix で表を出す。--write-doc で文書の表を更新する。"""
    if "--matrix" in sys.argv:
        print(matrix_markdown())
        return 0
    if "--write-doc" in sys.argv:
        path = ROOT / "doc" / "architecture.md"
        text = path.read_text(encoding="utf-8")
        head, rest = text.split(MATRIX_BEGIN, 1)
        _, tail = rest.split(MATRIX_END, 1)
        path.write_text(head + MATRIX_BEGIN + "\n" + matrix_markdown() + "\n" + MATRIX_END + tail, encoding="utf-8")
        return 0
    problems = violations() + check_doc_in_sync()
    for problem in problems:
        print(problem)
    print("layers: OK" if not problems else f"layers: {len(problems)} 件の違反")
    return 0 if not problems else 1


if __name__ == "__main__":
    sys.exit(main())
