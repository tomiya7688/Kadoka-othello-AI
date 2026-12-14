"""PyTorchの導入（GPUがあればCUDA版、無ければCPU版）。

使い方: python3 tools/setup_torch.py [--device auto|cuda|cpu] [--dry-run]
  --device auto（既定）: nvidia-smi でGPUを検出し、あればCUDA版、無ければCPU版を入れる。
  --device cuda / cpu: 検出を無視して、指定の版を入れる。
  --dry-run: 実行するpipコマンドだけを表示する。

手順:
  1. GPUの有無を判定する（nvidia-smi -L が成功すればGPUありとみなす）。
  2. PyTorch公式インデックス（cu126 / cpu）から導入を試す。
  3. 公式インデックスに届かない場合は、PyPIの既定版へフォールバックする。
  4. import して、使えるdeviceを表示する。
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys

# PyTorch公式インデックス。CUDA版は cu126、CPU版は cpu を使う。
CUDA_INDEX = "https://download.pytorch.org/whl/cu126"
CPU_INDEX = "https://download.pytorch.org/whl/cpu"


def has_nvidia_gpu() -> bool:
    """
    責務: NVIDIA GPUが使える環境かを判定する。
    処理: nvidia-smi -L を実行し、終了コード0ならGPUありとみなす。
    引数: なし。
    戻り値: GPUが見つかればTrue。nvidia-smiが無い・失敗した場合はFalse。
    副作用: 外部コマンドを1回実行する。
    エラー: 例外は投げない（判定できなければFalse）。
    """
    if shutil.which("nvidia-smi") is None:
        return False
    try:
        cp = subprocess.run(["nvidia-smi", "-L"], capture_output=True, text=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired):
        return False
    return cp.returncode == 0 and "GPU" in cp.stdout


def pip_command(index_url: str | None) -> list[str]:
    """
    責務: torch導入用のpipコマンドを組み立てる。
    処理: indexが指定されていれば --index-url を付ける。
    引数: index_url（PyTorch公式インデックスのURL。Noneなら既定のPyPI）。
    戻り値: subprocessに渡すコマンドの配列。
    副作用: なし。
    エラー: なし。
    """
    cmd = [sys.executable, "-m", "pip", "install", "torch"]
    if index_url is not None:
        cmd += ["--index-url", index_url]
    return cmd


def install(index_url: str | None, dry_run: bool) -> bool:
    """
    責務: 指定のインデックスからtorchを導入する。
    処理: pipを実行し、成功したかを返す。dry_runのときは表示だけする。
    引数: index_url（インデックスURL。Noneは既定のPyPI）、dry_run（Trueなら実行しない）。
    戻り値: 導入に成功すればTrue（dry_runのときはTrue）。
    副作用: dry_runでない場合はpipで大きなパッケージを導入する。
    エラー: pipが失敗した場合はFalseを返す。
    """
    cmd = pip_command(index_url)
    print("実行:", " ".join(cmd))
    if dry_run:
        return True
    return subprocess.run(cmd).returncode == 0


def verify() -> None:
    """
    責務: 導入したtorchが使えるかを確認して表示する。
    処理: import torch して、バージョンとCUDAの利用可否を表示する。
    引数: なし。
    戻り値: なし。
    副作用: 標準出力へ表示する。
    エラー: importに失敗した場合は、その旨を表示して終了コード1で終わる。
    """
    code = (
        "import torch;"
        "print('torch', torch.__version__);"
        "print('cuda利用可', torch.cuda.is_available())"
    )
    cp = subprocess.run([sys.executable, "-c", code])
    if cp.returncode != 0:
        print("ERROR: torchのimportに失敗しました。")
        sys.exit(1)


def main() -> int:
    """
    責務: 引数に従ってtorchを導入し、確認する。
    処理: deviceを決め、公式インデックスから導入し、失敗すれば既定のPyPIへフォールバックする。
    引数: コマンドライン引数（--device、--dry-run）。
    戻り値: 正常終了なら0、導入できなければ1。
    副作用: pipを実行し、標準出力へ表示する。
    エラー: 導入に失敗した場合は終了コード1。
    """
    parser = argparse.ArgumentParser(description="PyTorchの導入（GPU優先）")
    parser.add_argument("--device", choices=["auto", "cuda", "cpu"], default="auto")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()

    use_cuda = args.device == "cuda" or (args.device == "auto" and has_nvidia_gpu())
    print("導入する版:", "CUDA（GPU）" if use_cuda else "CPU")
    primary = CUDA_INDEX if use_cuda else CPU_INDEX

    if install(primary, args.dry_run):
        if not args.dry_run:
            verify()
        return 0

    print("公式インデックスから導入できなかったため、PyPIの既定版へフォールバックします。")
    if install(None, args.dry_run):
        if not args.dry_run:
            verify()
        return 0

    print("ERROR: torchを導入できませんでした。")
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
