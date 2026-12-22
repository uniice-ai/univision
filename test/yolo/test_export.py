"""构造静态 ONNX 输出，覆盖 C++ 检测器要求的布局。"""
from pathlib import Path
import tempfile
import unittest

import onnx
from onnx import helper, TensorProto

from univision_yolo.export import _validate


class ExportTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.path = Path(temp.name) / "test.onnx"

    def check_shape(self, shape):
        # 96×96 三层网格共 189 个候选，单类检测需要五个通道。
        image = helper.make_tensor_value_info("input", TensorProto.FLOAT, [1, 3, 96, 96])
        output = helper.make_tensor_value_info("output", TensorProto.FLOAT, shape)
        dims = helper.make_tensor("shape", TensorProto.INT64, [len(shape)], shape)
        node = helper.make_node("ConstantOfShape", ["shape"], ["output"])
        graph = helper.make_graph([node], "fixture", [image], [output], [dims])
        model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 17)])
        onnx.save(model, self.path)
        _validate(self.path, 96, 1)

    def test_single_class_grid(self):
        self.check_shape([1, 5, 189])

    def test_reject_wrong_candidate_count_layout_and_classes(self):
        for shape in ([1, 5, 188], [1, 189, 5], [1, 300, 6], [1, 6, 189]):
            with self.subTest(shape=shape), self.assertRaises(ValueError):
                self.check_shape(shape)
