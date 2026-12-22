"""合成多帧 ROS 2 回放，验证追踪历史与精确匹配的带框图。"""

import os
from pathlib import Path
import subprocess
import time
import unittest

from ament_index_python.packages import get_package_prefix
from diagnostic_msgs.msg import DiagnosticArray
import rclpy
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import Image
from univision_msgs.msg import Boxes, Frame
from vision_msgs.msg import Detection2DArray

from smoke import _fixture, _stop


class SyncTest(unittest.TestCase):

    def test_slower_tracking_and_unresponsive_viewer(self):
        # 1. 建立快速观察者和一个从不读取消息的订阅者。
        os.environ['ROS_LOCALHOST_ONLY'] = '1'
        rclpy.init()
        self.addCleanup(rclpy.shutdown)
        node = rclpy.create_node('sync_test')
        self.addCleanup(node.destroy_node)
        stalled = rclpy.create_node('stalled_viewer')
        self.addCleanup(stalled.destroy_node)
        qos = qos_profile_sensor_data
        stalled.create_subscription(Image, 'image_annotated', lambda _: None, qos)
        frames = node.create_publisher(Frame, 'internal/frames', qos)
        detections = node.create_publisher(Boxes, 'internal/detections', qos)
        images, tracks, keyed, reports = [], [], [], []
        node.create_subscription(Image, 'image_annotated', images.append, qos)
        node.create_subscription(Detection2DArray, 'tracks', tracks.append, qos)
        node.create_subscription(Boxes, 'internal/tracks', keyed.append, qos)
        node.create_subscription(DiagnosticArray, '/diagnostics', reports.append, 10)
        directory = Path(get_package_prefix('univision_ros')) / 'lib/univision_ros'
        for name in ('tracking', 'visualization'):
            args = [directory / f'{name}_node']
            if name == 'visualization':
                args += ['--ros-args', '-p', 'cache_capacity:=3']
            self.addCleanup(_stop, subprocess.Popen(args))
        deadline = time.monotonic() + 10
        while not (reports and frames.get_subscription_count()
                   and detections.get_subscription_count()
                   and node.count_subscribers('internal/tracks') >= 2
                   and node.count_publishers('image_annotated')
                   and node.count_publishers('tracks')):
            self.assertLess(time.monotonic(), deadline, '节点发现超时')
            rclpy.spin_once(node, timeout_sec=0.1)

        def spin_for(seconds):
            until = time.monotonic() + seconds
            while time.monotonic() < until:
                rclpy.spin_once(node, timeout_sec=0.005)

        # 2. 模拟 30 FPS 图像与 15 FPS 检测，结果固定滞后一帧。
        # 像素值、时间戳、框中心都编码帧号，错用最新底图时测试失败。
        pending = None
        for sequence in range(1, 31):
            frame, result = _fixture()
            frame.image.data = bytes([sequence]) * 30000
            frame.image.header.stamp.nanosec = sequence
            frame.key.sequence = sequence
            frame.key.timestamp_ns = sequence * 33333333
            frames.publish(frame)
            spin_for(0.015)
            if sequence % 2:
                result.key = frame.key
                result.boxes.header = frame.image.header
                center = result.boxes.detections[0].bbox.center.position
                center.x = 20.0 + sequence
                center.y = 70.0
                pending = result
            else:
                detections.publish(pending)
            spin_for(0.015)
        spin_for(2.1)

        # 3. 核对标准消息 ID、内部轨迹及底图，最后一张图中早期点已离开当前框。
        expected = list(range(1, 30, 2))
        self.assertEqual([i.header.stamp.nanosec for i in images], expected)
        self.assertEqual([t.header.stamp.nanosec for t in tracks], expected)
        self.assertEqual([t.key.sequence for t in keyed], expected)
        identity = tracks[0].detections[0].id
        for seq, image, track, result in zip(expected, images, tracks, keyed):
            self.assertEqual(image.data[0], seq)
            self.assertEqual(track.detections[0].id, identity)
            self.assertEqual(track.detections[0].bbox.center.position.x, 20 + seq)
            self.assertEqual(str(result.paths[0].track_id), identity)
            self.assertEqual(list(result.paths[0].xy[-2:]), [20 + seq, 70])
        offset = 70 * images[-1].step + 25 * 3
        self.assertEqual(list(images[-1].data[offset:offset + 3]), [72, 220, 96])
        status = next(item for report in reversed(reports) for item in report.status
                      if item.name.endswith('/sync'))
        stats = {metric.key: int(metric.value) for metric in status.values}
        self.assertEqual(stats['exact'], 15)
        self.assertEqual(stats['preview'], 0)
        self.assertEqual(stats['pending'], 0)
        self.assertGreater(stats['expired_frames'], 0)
        print('Frame sync:', stats)


if __name__ == '__main__':
    unittest.main()
