"""在同一测试图片上比较 PT 和导出 ONNX 的逐框结果。"""
import argparse
import json
from pathlib import Path


def read_result(directory):
    record = json.loads((directory / "predictions.jsonl").read_text(encoding="utf-8"))
    if not record["detections"]:
        raise ValueError(f"{directory} 没有检测框，无法验证转换")
    return record


def compare(reference, exported):
    for field in ("source", "frame", "width", "height"):
        if reference[field] != exported[field]:
            raise ValueError(f"输入不一致 {field}")
    remaining = list(exported["detections"])
    # 按同类框的坐标误差逐一匹配，容许置信度接近时输出顺序变化。
    for box in reference["detections"]:
        for index, other in enumerate(remaining):
            if (box["class_id"], box["name"]) != (other["class_id"], other["name"]):
                continue
            if abs(box["confidence"] - other["confidence"]) > 1e-3:
                continue
            if all(abs(a - b) <= 1 for a, b in zip(box["xyxy"], other["xyxy"], strict=True)):
                remaining.pop(index)
                break
        else:
            raise ValueError(f"ONNX 未找到匹配框 {box}")
    if remaining:
        raise ValueError(f"ONNX 多出 {len(remaining)} 个框")
    print(f"matched={len(reference['detections'])}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pt", type=Path)
    parser.add_argument("onnx", type=Path)
    args = parser.parse_args()
    compare(read_result(args.pt), read_result(args.onnx))
