"""ROS 2 进程离线烟测，验证重复帧的带框输出与事件去重。"""

import os
from pathlib import Path
import subprocess
import tempfile
import time
import unittest

from ament_index_python.packages import get_package_prefix
from diagnostic_msgs.msg import DiagnosticArray, DiagnosticStatus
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

    def test_event_subscriber_joins_late(self):
        # 1. 先建立可靠上游，暂不订阅事件输出。
        os.environ['ROS_LOCALHOST_ONLY'] = '1'
        rclpy.init()
        self.addCleanup(rclpy.shutdown)
        node = rclpy.create_node('late_event_listener')
        self.addCleanup(node.destroy_node)
        publisher = node.create_publisher(EventTrigger, 'internal/events', 50)
        directory = Path(get_package_prefix('univision_ros')) / 'lib/univision_ros'
        log = tempfile.TemporaryFile()
        self.addCleanup(log.close)
        self.addCleanup(_stop, subprocess.Popen([directory / "event_node"], stderr=log))
        topic = '/univision/event/trigger'
        deadline = time.monotonic() + 10
        while not (publisher.get_subscription_count() and node.count_publishers(topic)):
            self.assertLess(time.monotonic(), deadline, '事件节点发现超时')
            rclpy.spin_once(node, timeout_sec=0.05)

        # 2. 先验证事件节点已收到消息且正在等待下游，再开始延迟订阅。
        event = EventTrigger(camera_id='7', rule_id='6', track_ids=['9'])
        event.key.camera_id = 7
        event.key.session_id = 3
        event.key.sequence = 41
        event.key.timestamp_ns = event.trigger_timestamp_ns = 4100000000
        deadline = time.monotonic() + 5
        publisher.publish(event)
        while b"Event delivery pending" not in os.pread(log.fileno(), 65536, 0):
            self.assertLess(time.monotonic(), deadline, "事件未进入重试队列")
            rclpy.spin_once(node, timeout_sec=0.05)
        ready = time.monotonic() + 0.35
        while time.monotonic() < ready:
            rclpy.spin_once(node, timeout_sec=0.05)

        # 3. 在缓存期限内加入，随后发送新事件，核对补发顺序与主键。
        received = []
        self.assertLess(time.monotonic(), deadline)
        node.create_subscription(EventTrigger, topic, received.append, 50)
        event.key.sequence = 42
        event.key.timestamp_ns = event.trigger_timestamp_ns = 4200000000
        publisher.publish(event)
        while len(received) < 2 and time.monotonic() < deadline:
            rclpy.spin_once(node, timeout_sec=0.05)
        # 继续观察多个刷新周期，重复发布也会使断言失败。
        end = time.monotonic() + 0.5
        while time.monotonic() < end:
            rclpy.spin_once(node, timeout_sec=0.05)
        self.assertEqual([msg.event_id for msg in received], [
            '7/3/41/4100000000/6/9', '7/3/42/4200000000/6/9'])
        self.assertEqual([msg.key.sequence for msg in received], [41, 42])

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
        rules = ('{classes: {pedestrian: 1}, events: [{id: 6, name: Seen, '
                 'event_type: 12, severity: 3, conditions: '
                 '{operator: AND, rules: [{type: object_appear}]}}]}')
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
        self.assertEqual(events[0].event_type, 12)
        self.assertEqual(events[0].severity, 3)
        self.assertEqual(events[0].class_names, ['pedestrian'])
        self.assertAlmostEqual(events[0].confidence, 0.9, places=5)
        self.assertEqual(events[0].key, frame.key)


    def test_diagnostics_and_retry(self):
        # 1. 空地址触发初始化异常。仅用已知无效配置，不请求外部服务。
        os.environ['ROS_LOCALHOST_ONLY'] = '1'
        rclpy.init()
        self.addCleanup(rclpy.shutdown)
        node = rclpy.create_node('univision_diagnostics_smoke')
        self.addCleanup(node.destroy_node)
        reports = []
        node.create_subscription(DiagnosticArray, '/diagnostics', reports.append, 10)
        raw = node.create_publisher(Image, 'image_raw', qos_profile_sensor_data)
        annotated = node.create_publisher(
            Image, 'image_annotated', qos_profile_sensor_data)
        directory = Path(get_package_prefix('univision_ros')) / 'lib/univision_ros'
        self.addCleanup(_stop, subprocess.Popen([directory / 'diagnostics_node']))
        stream = subprocess.Popen([directory / 'stream_node'],
                                  stderr=subprocess.PIPE, text=True)
        self.addCleanup(stream.stderr.close)
        self.addCleanup(_stop, stream)
        frame, _ = _fixture()

        # 2. 连续发布覆盖多个采样窗口和至少一次重试。
        deadline = time.monotonic() + 10
        while not all((raw.get_subscription_count(),
                       annotated.get_subscription_count())):
            self.assertLess(time.monotonic(), deadline, '节点发现超时')
            rclpy.spin_once(node, timeout_sec=0.1)
        end = time.monotonic() + 3
        while time.monotonic() < end:
            raw.publish(frame.image)
            annotated.publish(frame.image)
            rclpy.spin_once(node, timeout_sec=0.05)
        self.assertIsNone(stream.poll())
        _stop(stream)
        self.assertGreaterEqual(
            stream.stderr.read().count('Stream initialization failed'), 2)

        # 3. 输入有流量，跟踪无消息，资源统计仅覆盖诊断进程。
        self.assertTrue(reports)
        statuses = {s.name: s for s in reports[-1].status}
        self.assertEqual(statuses['/tracks'].level, DiagnosticStatus.STALE)
        image = statuses['/image_raw']
        self.assertEqual(image.level, DiagnosticStatus.OK)
        values = {v.key: float(v.value) for v in image.values}
        self.assertGreater(values['fps'], 0)
        self.assertGreaterEqual(values['last_receive_age_ms'], 0)
        process = statuses['/diagnostics_process']
        values = {v.key: float(v.value) for v in process.values}
        self.assertGreater(values['rss_mib'], 0)
        self.assertGreaterEqual(values['cpu_percent_one_core'], 0)


if __name__ == '__main__':
    unittest.main()
