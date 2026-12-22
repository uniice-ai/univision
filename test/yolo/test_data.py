"""用本地小样本验证 YOLO 检测数据集的训练输入边界。"""

from pathlib import Path
import tempfile
import unittest

from PIL import Image
import yaml

from univision_yolo.data import prepare_data


class PrepareDataTest(unittest.TestCase):

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        base = Path(temp.name)
        self.source = base / 'config' / 'source.yaml'
        self.source.parent.mkdir()
        self.root = base / 'dataset'
        self.output = base / 'output'
        self.output.mkdir()
        self.config = {
            'path': '../dataset',
            'train': 'images/train',
            'val': 'images/val',
            'names': {1: '车辆', 0: '行人'},
        }
        self._sample('train', 'a', 'red', '0 0.5 0.5 1 1')
        self._sample('val', 'b', 'blue', '1 0.4 0.3 0.2 0.2')

    def _sample(self, split, name, color, label):
        image = self.root / 'images' / split / (name + '.png')
        text = self.root / 'labels' / split / (name + '.txt')
        image.parent.mkdir(parents=True, exist_ok=True)
        text.parent.mkdir(parents=True, exist_ok=True)
        Image.new('RGB', (16, 16), color).save(image)
        text.write_text(label, encoding='utf-8')

    def _prepare(self, **overrides):
        data = yaml.safe_dump({**self.config, **overrides})
        self.source.write_text(data, encoding='utf-8')
        return prepare_data(self.source, self.output)

    def test_relative_root_and_background(self):
        self._sample('train', 'nested/empty', 'green', '')
        path = self._prepare()
        self.assertEqual(path, self.output / 'data.yaml')
        data = yaml.safe_load(path.read_text(encoding='utf-8'))
        self.assertEqual(data['names'], ['行人', '车辆'])
        self.assertEqual(data['nc'], 2)
        self.assertEqual(Path(data['path']), self.root.resolve())
        for split in ('train', 'val'):
            self.assertEqual(Path(data[split]), self.root.resolve() / 'images' / split)

    def test_paths_without_root_use_yaml_parent(self):
        self.config.pop('path')
        self.config.update(names=['pedestrian', 'vehicle'], nc=2,
                           train='../dataset/images/train', val='../dataset/images/val')
        self.assertTrue(self._prepare().is_file())

    def test_invalid_class_mapping(self):
        for names in (None, [], 'car', ['x', ' x '], [''], [3], {1: 'x'},
                      {0: 'x', 2: 'y'}, {0: 'x', '0': 'y'}):
            with self.subTest(names=names), self.assertRaises(ValueError):
                self._prepare(names=names)

    def test_rejects_duplicate_yaml_keys(self):
        self.source.write_text(
            'path: ../dataset\ntrain: images/train\nval: images/val\n'
            'names: {0: car, 0: truck, 1: person}\n', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, '重复键'):
            prepare_data(self.source, self.output)

    def test_requires_local_directories_and_consistent_count(self):
        for key, value in [('download', ''), ('train', ['images/train']),
                           ('val', 'https://example.invalid/data'),
                           ('test', 's3://example/remote'), ('nc', 1),
                           ('path', 'missing'), ('val', 'images/train')]:
            with self.subTest(field=key, value=value), self.assertRaises(ValueError):
                self._prepare(**{key: value})

    def test_invalid_annotations_do_not_create_output(self):
        for row in ('', '2 .5 .5 .2 .2', '-1 .5 .5 .2 .2', '0 .5 .5 .2',
                    '0 .5 .5 0 .2', '0 .5 .5 .2 -.1', '0 .5 .5 nan .2',
                    '0 .9 .5 .3 .2', '0 .5 .5 .1 .2 .3', '0 x .5 .1 .1',
                    '0 .5 .5 .1 .1\n0 .5 .5 .1 .1'):
            with self.subTest(row=row), self.assertRaises(ValueError):
                (self.root / 'labels/train/a.txt').write_text(row, encoding='utf-8')
                self._prepare()
        self.assertEqual(list(self.output.iterdir()), [])

    def test_missing_and_orphan_labels(self):
        (self.root / 'labels/train/extra.txt').touch()
        with self.assertRaisesRegex(ValueError, '没有对应图片'):
            self._prepare()
        (self.root / 'labels/train/a.txt').unlink()
        with self.assertRaisesRegex(ValueError, '缺少标签'):
            self._prepare()

    def test_renamed_image_leakage_and_corrupt_input(self):
        train = self.root / 'images/train/a.png'
        val = self.root / 'images/val/b.png'
        val.write_bytes(train.read_bytes())
        with self.assertRaisesRegex(ValueError, '相同图片'):
            self._prepare()
        val.write_bytes(b'broken')
        with self.assertRaises(ValueError):
            self._prepare()


if __name__ == '__main__':
    unittest.main()
