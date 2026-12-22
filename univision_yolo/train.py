"""使用本地预训练权重微调 YOLO 检测模型。"""
import argparse
from pathlib import Path

from .common import ROOT, load_model, new_run
from .data import prepare_data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", required=True, type=Path)
    parser.add_argument("--name", required=True)
    parser.add_argument("--weights", type=Path, default=ROOT / "model/yolov8n.pt")
    parser.add_argument("--epochs", type=int, default=50)
    parser.add_argument("--batch", type=int, default=8)
    parser.add_argument("--imgsz", type=int, default=640)
    parser.add_argument("--workers", type=int, default=0)
    parser.add_argument("--device", default="cpu")
    parser.add_argument("--seed", type=int, default=0)
    args = parser.parse_args()
    if args.weights.suffix != ".pt" or min(args.epochs, args.batch, args.imgsz) < 1:
        parser.error("训练需要 .pt 权重，epochs、batch、imgsz 必须为正")
    if args.workers < 0 or args.imgsz % 32:
        parser.error("workers 不能为负，imgsz 必须是 32 的倍数")

    # 1. 校验分组与标注，保存此次实验使用的绝对路径。
    run = new_run(args.name)
    data = prepare_data(args.data, run)
    model = load_model(args.weights)
    # 2. 复用独占目录，关闭会额外下载探测权重的 AMP 自检。
    model.train(data=str(data), project=str(run.parent), name=run.name,
                exist_ok=True, epochs=args.epochs, batch=args.batch,
                imgsz=args.imgsz, workers=args.workers, device=args.device,
                seed=args.seed, deterministic=True, save=True, plots=False,
                amp=False, cache=False)
    # 3. 下游导出和再次微调分别依赖最佳权重与末轮权重。
    for filename in ("best.pt", "last.pt"):
        path = run / "weights" / filename
        if not path.is_file() or not path.stat().st_size:
            raise RuntimeError(f"训练缺少权重 {path}")
        print(path)


if __name__ == "__main__":
    main()
