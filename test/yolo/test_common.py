"""实验目录约束。"""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from univision_yolo import common


class RunTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        root = patch.object(common, "ROOT", self.root)
        root.start()
        self.addCleanup(root.stop)

    def test_no_overwrite(self):
        self.assertEqual(common.new_run("run-1"), self.root / "model/my_train/run-1")
        with self.assertRaises(FileExistsError):
            common.new_run("run-1")

    def test_no_traversal(self):
        for name in ("", "..", "/tmp", "a/b", "../test", "a" * 65):
            with self.subTest(name=name), self.assertRaises(ValueError):
                common.new_run(name)

    def test_no_symlink(self):
        (self.root / "model").symlink_to(self.root)
        with self.assertRaises(ValueError):
            common.new_run("escape")
