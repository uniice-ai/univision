"""生成单输出和多输出 ONNX 测试图，不依赖权重或第三方包。"""

from pathlib import Path
import sys


def varint(value):
    """编码本图用到的非负 protobuf 整数。"""
    if value < 0:
        raise ValueError('unsigned fields only')
    data = bytearray()
    while value >= 128:
        data.append((value & 127) | 128)
        value >>= 7
    data.append(value)
    return bytes(data)


def field(number, value):
    """按 ONNX 的 onnx.proto 构造整数或长度前缀字段。"""
    if isinstance(value, int):
        return varint(number << 3) + varint(value)
    return varint((number << 3) | 2) + varint(len(value)) + value


def tensor(name, dimensions):
    """静态 FLOAT 类型的 ValueInfoProto。"""
    shape = b''.join(field(1, field(1, dim)) for dim in dimensions)
    tensor_type = field(1, 1) + field(2, shape)
    return field(1, name) + field(2, field(1, tensor_type))


def model():
    """使用 opset 13，沿通道维求均值并去掉该维。"""
    axes = field(1, b'axes') + field(8, 1) + field(20, 7)
    keepdims = field(1, b'keepdims') + field(3, 0) + field(20, 2)
    node = (field(1, b'rgb') + field(2, b'mean') + field(4, b'ReduceMean')
            + field(5, axes) + field(5, keepdims))
    graph = (field(1, node) + field(2, b'channel_mean')
             + field(11, tensor(b'rgb', (1, 3, 6, 4)))
             + field(12, tensor(b'mean', (1, 6, 4))))
    return field(1, 8) + field(7, graph) + field(8, field(2, 13))


def pair_model():
    """两输入两输出。减法不可交换，可检测错误的输入绑定顺序。"""
    graph = b''
    for operator, output in ((b'Add', b'sum'), (b'Sub', b'difference')):
        node = (field(1, b'left') + field(1, b'right') +
                field(2, output) + field(4, operator))
        graph += field(1, node)
    graph += field(2, b'pair')
    for name in (b'left', b'right'):
        graph += field(11, tensor(name, (1, 3)))
    for name in (b'sum', b'difference'):
        graph += field(12, tensor(name, (1, 3)))
    return field(1, 8) + field(7, graph) + field(8, field(2, 13))


if __name__ == '__main__':
    Path(sys.argv[1]).write_bytes(model())
    if len(sys.argv) > 2:
        Path(sys.argv[2]).write_bytes(pair_model())
