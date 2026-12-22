"""在安装 RKNN Toolkit2 的转换容器中导出 RK3588 模型。"""

import argparse
from pathlib import Path

from rknn.api import RKNN


def check(operation, status):
    if status != 0:
        raise RuntimeError(f"{operation} failed with RKNN status {status}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path("model/yolov8n.onnx"))
    parser.add_argument("--output", type=Path, default=Path("model/yolov8n.rknn"))
    args = parser.parse_args()
    if args.output.exists() or args.output.suffix != ".rknn":
        parser.error("choose an unused .rknn output path")

    # 1. 保留 ONNX 原始输入尺度。宿主预处理已把 RGB 映射到 [0, 1]。
    model = RKNN()
    try:
        check("config", model.config(target_platform="rk3588"))
        check("load_onnx", model.load_onnx(model=str(args.source)))
        # 2. 先生成非量化基准。INT8 需要另行校准和精度验收。
        check("build", model.build(do_quantization=False))
        check("export", model.export_rknn(str(args.output)))
    finally:
        model.release()


if __name__ == "__main__":
    main()
