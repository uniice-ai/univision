"""ROS 2 进程离线烟测，验证重复帧的带框输出与事件去重。"""

import os
from pathlib import Path
import subprocess
import time
import unittest

from ament_index_python.packages import get_package_prefix
import rclpy
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import Image
from univision_msgs.msg import Boxes, EventTrigger, Frame
from vision_msgs.msg import Detection2D, ObjectHypothesisWithPose


def _fixture():
    """同一采集键对应一张黑图和图像中心的目标。"""
    frame = Frame()
    frame.key.session_id = 1
    frame.key.sequence = 1
    frame.key.clock_domain = 3
    frame.key.timestamp_ns = 5000000000
    frame.image.encoding = 'bgr8'
    frame.image.width = frame.image.height = 100
    frame.image.step = 300
    frame.image.data = bytes(30000)

    batch = Boxes(key=frame.key)
    detection = Detection2D()
    center = detection.bbox.center.position
    center.x = center.y = 50.0
    detection.bbox.size_x = detection.bbox.size_y = 25.0
    result = ObjectHypothesisWithPose()
    result.hypothesis.class_id = '1'
    result.hypothesis.score = 0.9
    detection.results.append(result)
    batch.boxes.detections.append(detection)
    return frame, batch


def _stop(process):
    """仅终止本用例启动的子进程，超时后强制回收。"""
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise


class PipelineTest(unittest.TestCase):

    def test_repeated_input(self):
        # 1. 仅在本容器回环接口发现节点，保证失败路径也回收全部进程。
        os.environ['ROS_LOCALHOST_ONLY'] = '1'
        rclpy.init()
        self.addCleanup(rclpy.shutdown)
        node = rclpy.create_node('univision_smoke')
        self.addCleanup(node.destroy_node)
        qos = qos_profile_sensor_data
        images, events = [], []
        node.create_subscription(
            Image, 'image_annotated', images.append, qos)
        node.create_subscription(
            EventTrigger, '/univision/event/trigger', events.append, 50)
        frames = node.create_publisher(Frame, 'internal/frames', qos)
        boxes = node.create_publisher(Boxes, 'internal/detections', qos)

        directory = Path(get_package_prefix('univision_ros')) / 'lib/univision_ros'
        rules = ('events: [{id: 6, name: Seen, conditions: '
                 '{operator: AND, rules: [{type: object_appear}]}}]')
        for name in ('tracking', 'visualization', 'event'):
            args = [directory / f'{name}_node']
            if name == 'tracking':
                args.extend(['--ros-args', '-p', f"rules:='{rules}'"])
            self.addCleanup(_stop, subprocess.Popen(args))

        # 2. 等待端点完成发现，避免将启动时丢包误判为业务异常。
        deadline = time.monotonic() + 10
        while not all((frames.get_subscription_count(),
                       boxes.get_subscription_count(),
                       node.count_publishers('image_annotated'),
                       node.count_publishers('/univision/event/trigger'),
                       node.count_subscribers('internal/events'),
                       node.count_subscribers('internal/tracks'))):
            self.assertLess(time.monotonic(), deadline, '节点发现超时')
            rclpy.spin_once(node, timeout_sec=0.1)

        # 3. 重复发送同一帧，校验去重、事件来源与绘制结果。
        frame, batch = _fixture()
        for _ in range(10):
            frames.publish(frame)
            boxes.publish(batch)
            for _ in range(4):
                rclpy.spin_once(node, timeout_sec=0.05)
        self.assertEqual(len(images), 1)
        self.assertTrue(any(images[0].data))
        self.assertEqual(len(events), 1)
        self.assertEqual(events[0].event_name, 'Seen')
        self.assertEqual(events[0].key, frame.key)


if __name__ == '__main__':
    unittest.main()
