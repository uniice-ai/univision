"""Humble 视频回放，核对两种部署模式及关闭跟踪后的节点和输出。"""

import os
import subprocess
import time
import unittest

import rclpy
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import Image

from bringup import _shutdown


class LaunchReplayTest(unittest.TestCase):

    def test_replay(self):
        os.environ['ROS_LOCALHOST_ONLY'] = '1'
        rclpy.init()
        self.addCleanup(rclpy.shutdown)
        for mode in ('component', 'process'):
            with self.subTest(mode=mode):
                self._verify(mode)

    def _verify(self, mode):
        # 1. 先启动观察者，两个命名空间分别发现，避免上一轮残留干扰。
        namespace = '/test_' + mode
        observer = rclpy.create_node('verify', namespace=namespace)
        images = []
        observer.create_subscription(Image, 'image_annotated', images.append,
                                     qos_profile_sensor_data)
        process = subprocess.Popen([
            'ros2', 'launch', 'univision_bringup', 'pipeline.launch.py',
            'mode:=' + mode, 'namespace:=' + namespace, 'source_type:=video',
            'source_path:=dataset/vtest.avi', 'enable_tracking:=false',
            'use_intra_process:=false', 'enable_rtsp:=false'])
        try:
            # 2. 要求真实收到绘制结果，节点存在不足以证明推理可用。
            deadline = time.monotonic() + 15
            required = {'camera_node', 'detection_node', 'visualization_node',
                        'diagnostics_node'}
            while True:
                self.assertIsNone(process.poll())
                rclpy.spin_once(observer, timeout_sec=0.1)
                names = {name for name, ns in observer.get_node_names_and_namespaces()
                         if ns == namespace}
                if required <= names and images:
                    break
                self.assertLess(time.monotonic(), deadline, str(names))
            self.assertTrue(images[0].data)
            self.assertFalse({'tracking_node', 'event_node', 'stream_node'} & names)
            self.assertEqual('vision_container' in names, mode == 'component')
        finally:
            observer.destroy_node()
            _shutdown(process)


if __name__ == '__main__':
    unittest.main()
