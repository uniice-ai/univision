"""导出适用于 UniVision 检测器的静态 FP32 YOLO ONNX 模型。"""

import argparse
from pathlib import Path
import shutil
import tempfile

import onnx

from .common import load_model, new_run


def _shape(value: onnx.ValueInfoProto) -> list[int]:
    tensor = value.type.tensor_type
    if tensor.elem_type != onnx.TensorProto.FLOAT:
        raise ValueError("ONNX 输入和输出必须为 FP32")
    shape = [dim.dim_value for dim in tensor.shape.dim]
    if any(dim <= 0 for dim in shape):
        raise ValueError("ONNX 不支持动态或空维度")
    return shape


def _validate(path: Path, size: int, classes: int) -> None:
    """核对导出后的真实图结构，拒绝转置、多头或带 NMS 的输出。"""
    model = onnx.load(str(path))
    onnx.checker.check_model(model)
    graph = model.graph
    if len(graph.input) != 1 or len(graph.output) != 1:
        raise ValueError("需要单输入、单输出模型")
    if _shape(graph.input[0]) != [1, 3, size, size]:
        raise ValueError("输入形状必须为 [1,3,imgsz,imgsz]")
    output = _shape(graph.output[0])
    candidates = sum((size // stride) ** 2 for stride in (8, 16, 32))
    if output != [1, 4 + classes, candidates]:
        raise ValueError("输出形状与 YOLOv8 三层检测头不匹配")
    if any(node.op_type == "NonMaxSuppression" for node in graph.node):
        raise ValueError("模型不得内置 NMS")
    if not any(op.domain in ("", "ai.onnx") and op.version == 17
               for op in model.opset_import):
        raise ValueError("模型必须使用 ONNX opset 17")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--weights", required=True, type=Path)
    parser.add_argument("--name", required=True)
    parser.add_argument("--imgsz", type=int, default=640)
    parser.add_argument("--device", default="cpu")
    args = parser.parse_args()
    if args.weights.suffix != ".pt" or not args.weights.is_file():
        parser.error("请输入本地 .pt 权重文件")
    if args.imgsz <= 0 or args.imgsz % 32:
        parser.error("imgsz 必须是 32 的正整数倍")

    # 1. Ultralytics 默认将导出文件放在权重旁，先在新运行目录隔离权重。
    run = new_run(args.name)
    with tempfile.TemporaryDirectory(dir=run) as staging:
        local = Path(staging) / "model.pt"
        shutil.copyfile(args.weights, local)
        model = load_model(local)
        if model.task != "detect":
            raise ValueError("只支持目标检测模型")
        names = model.names
        labels = [names[index] for index in range(len(names))]
        if not labels or any(not label.strip() or "\n" in label or "\r" in label
                             for label in labels):
            raise ValueError("类别名称必须为非空单行文本")

        # 2. 保留原始候选框。后处理和按类别去重由 C++ 检测器执行。
        exported = Path(model.export(
            format="onnx", imgsz=args.imgsz, device=args.device, batch=1,
            opset=17, dynamic=False, half=False, int8=False, nms=False,
            simplify=False,
        ))
        if exported.resolve().parent != local.resolve().parent:
            raise RuntimeError("导出文件位于临时目录之外")
        _validate(exported, args.imgsz, len(labels))

        # 3. 校验通过后再发布模型，类别文件第 1 行对应类别 ID 0。
        (run / "classes.txt").write_text("\n".join(labels) + "\n", encoding="utf-8")
        exported.replace(run / "model.onnx")
    print(run)


if __name__ == "__main__":
    main()
