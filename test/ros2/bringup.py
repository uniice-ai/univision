"""离线验证 Humble 启动包及未启用跟踪时的带框图像。"""

import os
import signal
import subprocess
import time
import unittest

from ament_index_python.packages import get_package_share_path
import rclpy
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import Image
from univision_msgs.msg import Boxes, Frame

from smoke import _fixture


def _shutdown(process):
    if process.poll() is None:
        process.send_signal(signal.SIGINT)
    process.wait(timeout=10)


class BringupTest(unittest.TestCase):

    def test_entries(self):
        directory = get_package_share_path('univision_bringup') / 'launch'
        for name in ('camera', 'detection', 'tracking', 'event', 'visualization',
                     'stream', 'diagnostics', 'pipeline'):
            self.assertTrue((directory / f'{name}.launch.py').is_file())
        subprocess.run(['ros2', 'launch', 'univision_bringup',
                        'pipeline.launch.py', '--show-args'],
                       check=True, timeout=10, stdout=subprocess.PIPE)

    def test_detection_without_tracking(self):
        # 1. 只启动绘制进程，不映射相机，不加载模型。
        os.environ['ROS_LOCALHOST_ONLY'] = '1'
        rclpy.init()
        self.addCleanup(rclpy.shutdown)
        node = rclpy.create_node('bringup_test', namespace='/test_view')
        self.addCleanup(node.destroy_node)
        images = []
        node.create_subscription(Image, 'image_annotated', images.append,
                                 qos_profile_sensor_data)
        frames = node.create_publisher(Frame, 'internal/frames', qos_profile_sensor_data)
        results = node.create_publisher(Boxes, 'internal/detections', 10)
        process = subprocess.Popen([
            'ros2', 'launch', 'univision_bringup', 'visualization.launch.py',
            'namespace:=/test_view', 'enable_tracking:=false'])
        self.addCleanup(_shutdown, process)
        deadline = time.monotonic() + 12
        while not (frames.get_subscription_count() and results.get_subscription_count()
                   and node.count_publishers('image_annotated')):
            self.assertIsNone(process.poll())
            self.assertLess(time.monotonic(), deadline, '等待绘制节点超时')
            rclpy.spin_once(node, timeout_sec=0.1)

        # 2. 黑色底图只发送一次，无轨迹 ID 的框必须在原图坐标处可见。
        frame, boxes = _fixture()
        boxes.image_width = boxes.image_height = 100
        frames.publish(frame)
        results.publish(boxes)
        while not images:
            self.assertLess(time.monotonic(), deadline, '未收到带框图像')
            rclpy.spin_once(node, timeout_sec=0.1)
        image = images[0]
        self.assertEqual(image.header, frame.image.header)
        self.assertTrue(any(image.data[50 * image.step + 35 * 3:50 * image.step + 41 * 3]))
        self.assertFalse(node.count_publishers('internal/tracks'))


if __name__ == '__main__':
    unittest.main()
