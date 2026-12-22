"""在相同测试图片上比较 PT 和导出 ONNX 的逐框结果。"""
import argparse
import json
from pathlib import Path


def read_results(directory, smoke):
    """按来源核对两张合成图，单图模式仍要求恰好一条记录。"""
    lines = (directory / "predictions.jsonl").read_text(encoding="utf-8").splitlines()
    records = [json.loads(line) for line in lines]
    if smoke:
        records.sort(key=lambda row: row["source"])
        if [row["source"] for row in records] != ["0.png", "1.png"]:
            raise ValueError(f"{directory} 验证图片不完整")
    elif len(records) != 1:
        raise ValueError("预训练样本需要一条预测记录")
    for row in records:
        if not row["detections"]:
            raise ValueError(f"{directory} 没有检测框，无法验证转换")
        if smoke:
            image = directory / "visualizations" / (row["source"] + ".jpg")
            if (row["width"], row["height"]) != (96, 96) or not image.stat().st_size:
                raise ValueError(f"无效的可视化结果 {image}")
            if any((box["class_id"], box["name"]) != (0, "square")
                   for box in row["detections"]):
                raise ValueError("合成样本类别错误")
    return records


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
    parser.add_argument("--smoke", action="store_true")
    args = parser.parse_args()
    for pt, onnx in zip(read_results(args.pt, args.smoke),
                        read_results(args.onnx, args.smoke), strict=True):
        compare(pt, onnx)
