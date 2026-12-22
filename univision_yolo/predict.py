"""对本地图片、视频或目录逐帧检测，保存标注画面和原图坐标。"""

import argparse
import json
import math
from pathlib import Path
from typing import TextIO

import cv2

from .common import load_model, new_run


_IMAGES = {".bmp", ".jpeg", ".jpg", ".png", ".tif", ".tiff", ".webp"}
_VIDEOS = {".avi", ".m4v", ".mkv", ".mov", ".mp4", ".mpeg", ".mpg", ".webm"}


def _sources(source: Path) -> list[Path]:
    """在创建输出目录前固定输入清单，只遍历当前层。"""
    if source.is_file():
        candidates = [source]
    elif source.is_dir():
        candidates = sorted(source.iterdir())
    else:
        raise ValueError("输入必须是本地文件或目录")
    paths = [
        path for path in candidates
        if path.is_file() and path.suffix.lower() in _IMAGES | _VIDEOS
    ]
    if not paths:
        raise ValueError("没有找到支持的图片或视频")
    return paths


def _predict_frame(model, options: dict, frame, source: Path, index: int,
                   records: TextIO):
    """每帧写一条记录，空检测保留帧号，坐标以原图左上角为原点。"""
    result = model.predict(source=frame, **options)[0]
    if result.boxes is None:
        raise ValueError("需要目标检测模型")
    detections = []
    boxes = result.boxes.cpu()
    for class_id, score, xyxy in zip(boxes.cls, boxes.conf, boxes.xyxy):
        label = int(class_id)
        detections.append({
            "class_id": label,
            "name": result.names[label],
            "confidence": float(score),
            "xyxy": xyxy.tolist(),
        })
    record = {
        "source": source.name,
        "frame": index,
        "width": frame.shape[1],
        "height": frame.shape[0],
        "detections": detections,
    }
    records.write(json.dumps(record, ensure_ascii=False, allow_nan=False) + "\n")
    return result.plot()


def _predict_video(model, options: dict, source: Path, output: Path,
                   records: TextIO) -> None:
    """按解码顺序逐帧处理，输出无音轨的等帧率 MP4。"""
    reader = cv2.VideoCapture(str(source.resolve()), cv2.CAP_FFMPEG)
    writer = cv2.VideoWriter()
    try:
        # 1. 以首帧的实际尺寸为准，避免容器元数据与解码画面不符。
        ok, frame = reader.read()
        if not ok:
            raise ValueError(f"视频无法解码: {source.name}")
        fps = reader.get(cv2.CAP_PROP_FPS)
        if not math.isfinite(fps) or fps <= 0:
            fps = 30.0
        height, width = frame.shape[:2]
        codec = cv2.VideoWriter_fourcc(*"mp4v")
        if not writer.open(str(output), codec, fps, (width, height)):
            raise RuntimeError("无法初始化 MP4 编码器")

        # 2. 不缓存整段视频。尺寸变化时显式失败，避免编码器静默丢帧。
        index = 0
        while ok:
            if frame.shape[:2] != (height, width):
                raise ValueError("视频帧尺寸发生变化")
            writer.write(_predict_frame(model, options, frame, source, index, records))
            index += 1
            ok, frame = reader.read()
    finally:
        writer.release()
        reader.release()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--weights", required=True, type=Path)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--name", required=True)
    parser.add_argument("--imgsz", type=int, default=640)
    parser.add_argument("--device", default="cpu")
    parser.add_argument("--conf", type=float, default=0.25)
    parser.add_argument("--iou", type=float, default=0.45)
    args = parser.parse_args()
    if args.imgsz <= 0 or not (0 <= args.conf <= 1 and 0 <= args.iou <= 1):
        parser.error("imgsz 必须为正，conf 和 iou 必须在 [0, 1] 内")

    # 1. 固定正方形输入，兼容静态 ONNX。保存逻辑由本模块独立管理。
    paths = _sources(args.source)
    model = load_model(args.weights)
    run = new_run(args.name)
    visualizations = run / "visualizations"
    visualizations.mkdir()
    options = dict(imgsz=args.imgsz, device=args.device, conf=args.conf,
                   iou=args.iou, rect=False, save=False, verbose=False,
                   project=str(run.parent), name=run.name, exist_ok=True)

    # 2. 保留原扩展名作为文件名的一部分，防止同名图片和视频互相覆盖。
    with (run / "predictions.jsonl").open("x", encoding="utf-8") as records:
        for path in paths:
            if path.suffix.lower() in _VIDEOS:
                output = visualizations / (path.name + ".mp4")
                _predict_video(model, options, path, output, records)
                continue
            frame = cv2.imread(str(path), cv2.IMREAD_COLOR)
            if frame is None:
                raise ValueError(f"图片无法解码: {path.name}")
            annotated = _predict_frame(model, options, frame, path, 0, records)
            if not cv2.imwrite(str(visualizations / (path.name + ".jpg")), annotated):
                raise RuntimeError("无法保存标注图片")
    print(run)


if __name__ == "__main__":
    main()
