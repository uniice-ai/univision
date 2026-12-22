"""训练、推理和导出的公共路径与模型约束。"""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


def new_run(name: str) -> Path:
    """独占一个实验目录，失败时也保留现场。"""
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}", name):
        raise ValueError("实验名只能使用字母、数字、下划线和短横线，以字母或数字开头")
    base = ROOT / "model" / "my_train"
    if base.parent.is_symlink() or base.is_symlink():
        raise ValueError("实验根目录不能使用符号链接")
    run = base / name
    run.mkdir(parents=True, exist_ok=False)
    return run


def load_model(weights: Path):
    """只加载可信的本地检测权重，避免按名称自动下载。"""
    from ultralytics import YOLO

    path = weights.resolve(strict=True)
    if not path.is_file() or path.suffix not in {".pt", ".onnx"}:
        raise ValueError("需要本地 .pt 或 .onnx 权重")
    model = YOLO(str(path), task="detect")
    if model.task != "detect":
        raise ValueError("仅支持目标检测模型")
    return model
