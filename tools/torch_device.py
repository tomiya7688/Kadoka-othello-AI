"""学習コード用のdevice選択（GPU優先、無ければCPU）。

使い方（ライブラリとして）:
  from tools.torch_device import select_device
  device = select_device()  # "cuda" または "cpu"
"""

from __future__ import annotations


def select_device(prefer: str = "cuda") -> str:
    """
    責務: 学習に使うdeviceを決める。GPUが使えればGPUを優先する。
    処理: torch.cuda.is_available() を確認し、使えれば prefer（既定 "cuda"）、使えなければ "cpu" を返す。
    引数: prefer（GPUが使える時に返す名前。既定 "cuda"）。
    戻り値: "cuda" または "cpu" の文字列。
    副作用: torch を import する。
    エラー: torch が導入されていない場合は ImportError を投げる。その場合は tools/setup_torch.py で導入する。
    """
    import torch

    if prefer == "cuda" and torch.cuda.is_available():
        return "cuda"
    return "cpu"
