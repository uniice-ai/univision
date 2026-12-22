"""分开测量上游 DDS 确认和下游事件接收，使用独立的 Humble 进程。"""

import os
from pathlib import Path
import subprocess
import time
import unittest

from ament_index_python.packages import get_package_prefix
import rclpy
from rclpy.duration import Duration
from univision_msgs.msg import EventTrigger


def _stop(process):
    """回收本测试启动的事件节点。"""
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise


class EventAckTest(unittest.TestCase):

    def test_delivery_and_ack(self):
        # 1. 在同一个容器内建立可靠输入与输出，避免跨机器比较时钟。
        os.environ['ROS_LOCALHOST_ONLY'] = '1'
        rclpy.init()
        self.addCleanup(rclpy.shutdown)
        node = rclpy.create_node('event_ack_probe')
        self.addCleanup(node.destroy_node)
        publisher = node.create_publisher(EventTrigger, 'internal/events', 50)
        received = []
        topic = '/univision/event/trigger'
        node.create_subscription(
            EventTrigger, topic,
            lambda msg: received.append((msg.event_id, time.monotonic())), 50)
        binary = Path(get_package_prefix('univision_ros')) / 'lib/univision_ros/event_node'
        process = subprocess.Popen([binary])
        self.addCleanup(_stop, process)
        deadline = time.monotonic() + 10
        while not (publisher.get_subscription_count() and node.count_publishers(topic)):
            self.assertIsNone(process.poll())
            self.assertLess(time.monotonic(), deadline, '事件节点发现超时')
            rclpy.spin_once(node, timeout_sec=0.02)

        # 2. 上一条已收包且已确认后才发送下一条，使累计确认对应单个待测事件。
        for sequence in range(1, 5):
            event = EventTrigger(camera_id='7', rule_id='6', track_ids=['9'])
            event.key.camera_id = 7
            event.key.session_id = 3
            event.key.sequence = sequence
            event.key.timestamp_ns = event.trigger_timestamp_ns = sequence * 1000000
            start = time.monotonic()
            publisher.publish(event)
            ack = None
            while ack is None or len(received) < sequence:
                self.assertIsNone(process.poll())
                self.assertLess(time.monotonic() - start, 6,
                                f'seq={sequence} ack={ack} received={received}')
                if ack is None and publisher.wait_for_all_acked(Duration(nanoseconds=0)):
                    ack = time.monotonic()
                rclpy.spin_once(node, timeout_sec=0.01)

            # 3. 按原始事件 ID 校验顺序，时间仅记录，不假设确认和接收的先后。
            self.assertEqual(len(received), sequence)
            event_id, arrival = received[-1]
            self.assertEqual(event_id, f'7/3/{sequence}/{event.key.timestamp_ns}/6/9')
            print(f'seq={sequence} receive_ms={(arrival-start)*1000:.1f} '
                  f'ack_ms={(ack-start)*1000:.1f}', flush=True)


if __name__ == '__main__':
    unittest.main()
