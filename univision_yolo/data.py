"""校验本地 YOLO 检测数据集，生成与训练工作目录无关的配置。"""

import hashlib
import math
from pathlib import Path
import re

from PIL import Image
import yaml


_IMAGE_SUFFIXES = {
    '.bmp', '.dng', '.heic', '.jpeg', '.jpg', '.mpo', '.pfm', '.png',
    '.tif', '.tiff', '.webp',
}


class _DatasetLoader(yaml.SafeLoader):
    """避免 YAML 静默覆盖同一个类别编号或分组路径。"""

    def construct_mapping(self, node, deep=False):
        mapping = super().construct_mapping(node, deep=deep)
        if len(mapping) != len(node.value):
            raise ValueError('数据配置包含重复键')
        return mapping

    def construct_scalar(self, node):
        value = super().construct_scalar(node)
        if '://' in value:
            raise ValueError('数据配置禁止使用 URL')
        return value


def _directory(base: Path, value: str, field: str) -> Path:
    """只接受本地目录，拒绝外部 URI、远端共享和图像清单。"""
    if (not isinstance(value, str) or not value.strip()
            or re.match(r'^[a-zA-Z][a-zA-Z0-9+.-]*:', value.strip())
            or value.startswith(('//', '\\\\'))):
        raise ValueError(f'{field} 必须是本地目录')
    path = (base / value).resolve()
    if not path.is_dir():
        raise ValueError(f'{field} 目录不存在: {path}')
    return path


def _classes(config: dict) -> list[str]:
    names = config.get('names')
    if isinstance(names, dict):
        indexed = {}
        for key, name in names.items():
            if not re.fullmatch(r'0|[1-9][0-9]*', str(key)) or int(key) in indexed:
                raise ValueError('names 的类别 ID 必须是唯一的非负整数')
            indexed[int(key)] = name
        if set(indexed) != set(range(len(indexed))):
            raise ValueError('names 的类别 ID 必须从 0 开始连续编号')
        names = [indexed[i] for i in range(len(indexed))]
    if not isinstance(names, list) or not names:
        raise ValueError('names 必须是非空列表或字典')
    if any(not isinstance(name, str) or not name.strip() for name in names):
        raise ValueError('类别名称必须为非空字符串')
    names = [name.strip() for name in names]
    if len(set(names)) != len(names):
        raise ValueError('类别名称不能重复')
    nc = config.get('nc', len(names))
    if type(nc) is not int or nc != len(names):
        raise ValueError('nc 与 names 的类别数量不一致')
    return names


def _valid_axis(center: float, size: float) -> bool:
    # 坐标按图像宽高归一化，容忍文本小数舍入造成的边界微差。
    return (math.isfinite(center) and 0 <= center <= 1 and 0 < size <= 1
            and center - size / 2 >= -1e-6 and center + size / 2 <= 1 + 1e-6)


def _check_labels(path: Path, classes: int) -> bool:
    """空文件表示背景。缺失文件不能与明确标注的背景混淆。"""
    if not path.is_file():
        raise ValueError(f'缺少标签: {path}')
    boxes = set()
    for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        fields = line.split()
        if not fields:
            continue
        where = f'{path}:{number}'
        if len(fields) != 5 or not re.fullmatch(r'[0-9]+', fields[0]):
            raise ValueError(f'{where} 需要类别 ID 和四个框坐标')
        category = int(fields[0])
        if category >= classes:
            raise ValueError(f'{where} 类别 ID 越界')
        try:
            x, y, width, height = map(float, fields[1:])
        except ValueError as error:
            raise ValueError(f'{where} 框坐标不是数字') from error
        if not _valid_axis(x, width) or not _valid_axis(y, height):
            raise ValueError(f'{where} 标注框无效或超出图片边界')
        box = (category, x, y, width, height)
        if box in boxes:
            raise ValueError(f'{where} 标注框重复')
        boxes.add(box)
    return bool(boxes)


def _check_split(images: Path, classes: int, train: set[bytes]) -> set[bytes]:
    """按最后一层 images 映射同级 labels，保留子目录结构。"""
    root = next((p for p in (images, *images.parents) if p.name == 'images'), None)
    if root is None:
        raise ValueError(f'图片目录必须包含 images 路径段: {images}')
    labels = root.with_name('labels') / images.relative_to(root)
    fingerprints = set()
    matched = set()
    annotated = False
    for image in sorted(images.rglob('*')):
        if image.is_symlink() and image.is_dir():
            raise ValueError(f'请勿使用符号链接子目录: {image}')
        if not image.is_file() or image.suffix.lower() not in _IMAGE_SUFFIXES:
            continue
        relative = image.relative_to(images)
        if 'images' in relative.parent.parts:
            raise ValueError(f'图片路径中不能嵌套 images 目录: {image}')
        label = (labels / relative).with_suffix('.txt')
        if label in matched:
            raise ValueError(f'多张图片共用同一标签: {label}')
        matched.add(label)
        with Image.open(image) as decoded:
            decoded.load()
            if f'.{decoded.format.lower()}' not in _IMAGE_SUFFIXES:
                raise ValueError(f'图片内容格式不支持: {image}')
            if min(decoded.size) < 10:
                raise ValueError(f'图片宽高必须至少为 10 像素: {image}')
        digest = hashlib.sha256(image.read_bytes()).digest()
        if digest in train:
            raise ValueError(f'train 和 val 包含相同图片: {image}')
        fingerprints.add(digest)
        if _check_labels(label, classes):
            annotated = True
    if not annotated:
        raise ValueError(f'每个分组至少需要一张有目标标注的图片: {images}')
    for label in labels.rglob('*.txt'):
        if label not in matched:
            raise ValueError(f'标签没有对应图片: {label}')
    return fingerprints


def prepare_data(source: Path, output: Path) -> Path:
    """检查两个分组后写入 output/data.yaml，非法配置或样本抛出 ValueError。"""
    if not source.is_file() or not output.is_dir():
        raise ValueError('需要存在的数据配置文件和输出目录')
    target = output / 'data.yaml'
    if target.is_symlink() or (target.exists() and target.samefile(source)):
        raise ValueError('输出路径不能覆盖源配置或指向符号链接')
    try:
        # 1. 只传递训练必需的字段，不将下载脚本等扩展项交给训练器。
        config = yaml.load(source.read_text(encoding='utf-8'), Loader=_DatasetLoader)
        if not isinstance(config, dict) or 'download' in config:
            raise ValueError('需要本地数据配置，禁止 download 字段')
        names = _classes(config)
        root = _directory(source.resolve().parent, config.get('path', '.'), 'path')
        train = _directory(root, config.get('train'), 'train')
        val = _directory(root, config.get('val'), 'val')
        # 2. 排除相同、嵌套目录和复制改名的重复图片。
        if train == val or train in val.parents or val in train.parents:
            raise ValueError('train 与 val 目录不能重叠')
        fingerprints = _check_split(train, len(names), set())
        _check_split(val, len(names), fingerprints)
    except (OSError, yaml.YAMLError) as error:
        raise ValueError(f'数据集读取失败: {error}') from error

    # 3. 首次写入发生在所有样本通过校验后。绝对路径避免训练器再次重定位。
    normalized = {'path': str(root), 'train': str(train), 'val': str(val),
                  'nc': len(names), 'names': names}
    target.write_text(yaml.safe_dump(normalized, allow_unicode=True,
                                     sort_keys=False), encoding='utf-8')
    return target
