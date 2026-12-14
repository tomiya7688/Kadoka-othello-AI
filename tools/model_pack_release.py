"""Advanced model pack の release 生成と検査（#342）。標準ライブラリのみ・外部通信なし。

使い方:
  python3 tools/model_pack_release.py pack --metadata M.json --artifact-dir DIR --out OUT
      宣言（model_pack.json）・再現可能なアーカイブ（<id>-<version>.tar.gz）・SHA256SUMS を OUT に作る。
  python3 tools/model_pack_release.py check-source [--root REPO]
      標準ソースパッケージ（git の追跡ファイル）に重みファイルや大きなファイルが無いかを確かめる。
  python3 tools/model_pack_release.py selftest
      生成の再現性（同じ入力で同じバイト列）と、検査の失敗検出を一時フォルダで確かめる。

方針:
  - 成果物（重み）は build の出力（--artifact-dir）から読み、ソースツリー（src・tools・doc）には書かない。
  - 宣言の sha256 とサイズは成果物の実体から計算する。タイムスタンプや実行環境を入れない。
  - アーカイブは entry を名前順にし、mtime・uid・gid を 0 に固定して作る（同じ入力なら同じバイト列）。
  - 実モデルの学習・実際の release への upload は行わない（release upload の hook は後続）。
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import io
import json
import os
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
SCHEMA_ID = "kadoka.model_pack"
SCHEMA_VERSION = 1
MAX_SOURCE_FILE_BYTES = 1024 * 1024  # 標準ソースに置いてよい 1 ファイルの上限（1 MiB）
WEIGHT_SUFFIXES = (".bin", ".onnx", ".pt", ".pth", ".safetensors", ".ckpt", ".npz", ".h5", ".weights")
# 検査の対象外にするフォルダ（ビルドの出力と VCS の内部）
SKIP_DIR_NAMES = {".git", "build", "node_modules", "__pycache__"}
SOURCE_DIRS_FOR_OUTPUT = ("src", "tools", "doc")


def fail(message: str) -> None:
    """利用者に見せる失敗の文を出し、終了コード 1 で終える。"""
    print(f"エラー: {message}", file=sys.stderr)
    raise SystemExit(1)


def sha256_of_file(path: Path) -> str:
    """ファイルの sha256 を『sha256:<64桁>』の形式で返す（宣言と同じ形式）。"""
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 16), b""):
            digest.update(chunk)
    return "sha256:" + digest.hexdigest()


def is_valid_relative_path(path: str) -> bool:
    """成果物のパスが pack の内側の相対パスかを確かめる（C++ 側の規則と同じ）。"""
    if not path or path.startswith("/") or ":" in path or "\\" in path:
        return False
    parts = path.split("/")
    return all(part not in ("", ".", "..") for part in parts)


def build_manifest(metadata: dict, artifact_dir: Path) -> dict:
    """metadata と成果物の実体から、schema v1 の宣言（dict）を作る。検証も行う。"""
    if metadata.get("model_class") not in ("standard", "advanced"):
        fail("model_class は standard か advanced にしてください")
    artifact_paths = sorted(metadata.get("artifacts", []))
    if metadata["model_class"] == "standard" and artifact_paths:
        fail("standard は成果物を持てません")
    if metadata["model_class"] == "advanced" and not artifact_paths:
        fail("advanced は成果物を 1 件以上指定してください")

    artifacts = []
    for relative in artifact_paths:
        if not is_valid_relative_path(relative):
            fail(f"成果物のパスが不正です: {relative}")
        source = artifact_dir / relative
        if not source.is_file() or source.is_symlink():
            fail(f"成果物が見つからないか、通常のファイルではありません: {relative}")
        artifacts.append({
            "path": relative,
            "size_bytes": source.stat().st_size,
            "sha256": sha256_of_file(source),
        })

    manifest = {
        "schema_id": SCHEMA_ID,
        "schema_version": SCHEMA_VERSION,
        "id": metadata["id"],
        "version": metadata["version"],
        "model_class": metadata["model_class"],
        "model_type": metadata["model_type"],
        "capability": metadata["capability"],
        "resources": metadata.get("resources", {}),
        "artifacts": artifacts,
        "license": metadata["license"],
        "training_version": metadata["training_version"],
    }
    if "strength_estimate" in metadata:
        manifest["strength_estimate"] = metadata["strength_estimate"]
    return manifest


def write_reproducible_archive(manifest_bytes: bytes, artifact_dir: Path, artifact_paths: list[str], dest: Path) -> None:
    """宣言と成果物を、同じ入力で同じバイト列になるアーカイブ（tar.gz）にする。"""
    entries: list[tuple[str, bytes | Path]] = [("model_pack.json", manifest_bytes)]
    for relative in sorted(artifact_paths):
        entries.append((relative, artifact_dir / relative))
    entries.sort(key=lambda item: item[0])

    buffer = io.BytesIO()
    # gzip の mtime と tar の属性を固定し、実行時刻や所有者を入れない
    with gzip.GzipFile(filename="", mode="wb", fileobj=buffer, mtime=0) as gz:
        with tarfile.open(fileobj=gz, mode="w", format=tarfile.USTAR_FORMAT) as archive:
            for name, content in entries:
                info = tarfile.TarInfo(name=name)
                data = content if isinstance(content, bytes) else content.read_bytes()
                info.size = len(data)
                info.mtime = 0
                info.uid = info.gid = 0
                info.uname = info.gname = ""
                info.mode = 0o644
                archive.addfile(info, io.BytesIO(data))
    dest.write_bytes(buffer.getvalue())


def cmd_pack(args: argparse.Namespace) -> int:
    """宣言・アーカイブ・SHA256SUMS を出力先に作る。"""
    out = Path(args.out).resolve()
    artifact_dir = Path(args.artifact_dir).resolve()
    # ソースツリーを汚さない。出力先が src・tools・doc の中なら拒否する
    for name in SOURCE_DIRS_FOR_OUTPUT:
        source_dir = (REPO_ROOT / name).resolve()
        if out == source_dir or source_dir in out.parents:
            fail(f"出力先がソースツリーの中です（{name}）。build の出力先を指定してください")

    metadata = json.loads(Path(args.metadata).read_text(encoding="utf-8"))
    manifest = build_manifest(metadata, artifact_dir)
    manifest_bytes = (json.dumps(manifest, indent=2, sort_keys=True, ensure_ascii=False) + "\n").encode("utf-8")

    out.mkdir(parents=True, exist_ok=True)
    archive_name = f"{manifest['id']}-{manifest['version']}.tar.gz"
    artifact_paths = [artifact["path"] for artifact in manifest["artifacts"]]
    write_reproducible_archive(manifest_bytes, artifact_dir, artifact_paths, out / archive_name)
    (out / "model_pack.json").write_bytes(manifest_bytes)

    archive_digest = sha256_of_file(out / archive_name)
    (out / "SHA256SUMS").write_text(f"{archive_digest[len('sha256:'):]}  {archive_name}\n", encoding="utf-8")
    print(f"作成しました: {out / archive_name}")
    return 0


def list_repository_files(root: Path) -> list[Path]:
    """標準ソースパッケージの対象ファイルを列挙する。git の追跡ファイルを優先し、無ければ木を歩く。"""
    try:
        listed = subprocess.run(
            ["git", "-C", str(root), "ls-files", "-z"],
            check=True, capture_output=True,
        ).stdout.decode("utf-8", errors="replace")
        return [root / name for name in listed.split("\0") if name]
    except (OSError, subprocess.CalledProcessError):
        files: list[Path] = []
        for dirpath, dirnames, filenames in os.walk(root):
            dirnames[:] = [name for name in dirnames if name not in SKIP_DIR_NAMES and not name.startswith("build")]
            files.extend(Path(dirpath) / name for name in filenames)
        return files


def find_source_violations(root: Path) -> list[str]:
    """重みらしい拡張子と、上限を超える大きなファイルを列挙する。"""
    violations: list[str] = []
    for path in list_repository_files(root):
        if not path.is_file():
            continue
        relative = path.relative_to(root).as_posix()
        if path.name.lower().endswith(WEIGHT_SUFFIXES):
            violations.append(f"重みらしいファイル: {relative}")
        elif path.stat().st_size > MAX_SOURCE_FILE_BYTES:
            violations.append(f"大きすぎるファイル: {relative}（{path.stat().st_size} バイト）")
    return violations


def cmd_check_source(args: argparse.Namespace) -> int:
    """標準ソースに重みや大きなファイルが無いことを確かめる。違反があれば失敗にする。"""
    root = Path(args.root).resolve()
    violations = find_source_violations(root)
    for violation in violations:
        print(f"違反: {violation}", file=sys.stderr)
    if violations:
        return 1
    print("標準ソースに重みや大きなファイルはありません")
    return 0


def cmd_selftest(_: argparse.Namespace) -> int:
    """生成の再現性と検査の失敗検出を、一時フォルダで確かめる。"""
    with tempfile.TemporaryDirectory(prefix="model_pack_selftest_") as tmp:
        base = Path(tmp)
        artifact_dir = base / "build_output"
        (artifact_dir / "weights").mkdir(parents=True)
        (artifact_dir / "weights" / "model.bin").write_bytes(b"selftest weights\n" * 16)
        metadata = {
            "id": "adv.selftest",
            "version": "0.1.0",
            "model_class": "advanced",
            "model_type": "policy_value",
            "capability": {
                "supported_board_sizes": [8],
                "player_selectable_board_sizes": [8],
                "supported_variants": ["standard"],
                "roles": ["player"],
                "capability_version": 1,
            },
            "resources": {"ram_mb": 1024, "gpu": "gpu_optional", "threads": 2},
            "artifacts": ["weights/model.bin"],
            "license": "CC0-1.0",
            "training_version": "selftest",
        }
        metadata_path = base / "metadata.json"
        metadata_path.write_text(json.dumps(metadata), encoding="utf-8")

        first = base / "out_first"
        second = base / "out_second"
        for target in (first, second):
            if cmd_pack(argparse.Namespace(metadata=str(metadata_path), artifact_dir=str(artifact_dir), out=str(target))) != 0:
                fail("selftest: pack が失敗しました")

        # 同じ入力から、宣言もアーカイブも同じバイト列になる（再現性）
        for name in ("model_pack.json", "adv.selftest-0.1.0.tar.gz", "SHA256SUMS"):
            if (first / name).read_bytes() != (second / name).read_bytes():
                fail(f"selftest: 再現性がありません: {name}")

        # 宣言の sha256 は、成果物の実体の hashlib の値と一致する
        manifest = json.loads((first / "model_pack.json").read_text(encoding="utf-8"))
        expected = "sha256:" + hashlib.sha256((artifact_dir / "weights" / "model.bin").read_bytes()).hexdigest()
        if manifest["artifacts"][0]["sha256"] != expected:
            fail("selftest: 宣言の sha256 が一致しません")

        # 出力先がソースツリーの中なら拒否する
        try:
            cmd_pack(argparse.Namespace(metadata=str(metadata_path), artifact_dir=str(artifact_dir),
                                        out=str(REPO_ROOT / "src" / "should_not_write")))
        except SystemExit:
            pass
        else:
            fail("selftest: ソースツリーへの出力を拒否できませんでした")
        if (REPO_ROOT / "src" / "should_not_write").exists():
            fail("selftest: ソースツリーに書いてしまいました")

        # 重みを置いた木は検査で見つかる。普通のソースだけの木は通る
        tree = base / "tree"
        (tree / "src").mkdir(parents=True)
        (tree / "src" / "main.cpp").write_text("int main() { return 0; }\n", encoding="utf-8")
        if find_source_violations(tree):
            fail("selftest: 普通のソースを違反とみなしました")
        (tree / "src" / "model.onnx").write_bytes(b"weights")
        if not any("model.onnx" in item for item in find_source_violations(tree)):
            fail("selftest: 重みらしいファイルを見つけられませんでした")

    print("model pack release selftest: OK")
    return 0


def main(argv: list[str] | None = None) -> int:
    """サブコマンドを振り分ける。"""
    parser = argparse.ArgumentParser(description="Advanced model pack の release 生成と検査（#342）")
    sub = parser.add_subparsers(dest="command", required=True)

    pack = sub.add_parser("pack", help="宣言とアーカイブを作る")
    pack.add_argument("--metadata", required=True)
    pack.add_argument("--artifact-dir", required=True)
    pack.add_argument("--out", required=True)
    pack.set_defaults(func=cmd_pack)

    check = sub.add_parser("check-source", help="標準ソースに重みが無いかを確かめる")
    check.add_argument("--root", default=str(REPO_ROOT))
    check.set_defaults(func=cmd_check_source)

    selftest = sub.add_parser("selftest", help="一時フォルダで自己検査する")
    selftest.set_defaults(func=cmd_selftest)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
