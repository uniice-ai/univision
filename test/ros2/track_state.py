"""通过 Humble 独立跟踪节点核对生命周期和兼容话题的逐帧输出。"""

import os
from pathlib import Path
import subprocess
import time
import unittest

from ament_index_python.packages import get_package_prefix
import rclpy
from rclpy.qos import QoSProfile, ReliabilityPolicy
from std_msgs.msg import Header
from univision_msgs.msg import Boxes, TrackState, TrackStateArray
from vision_msgs.msg import Detection2DArray

from smoke import _fixture, _stop


class TrackStateTest(unittest.TestCase):

    def setUp(self):
        os.environ['ROS_LOCALHOST_ONLY'] = '1'
        rclpy.init()
        self.addCleanup(rclpy.shutdown)
        self.node = rclpy.create_node('track_state_test')
        self.addCleanup(self.node.destroy_node)
        qos = QoSProfile(depth=5, reliability=ReliabilityPolicy.BEST_EFFORT)
        self.inputs = self.node.create_publisher(Boxes, 'internal/detections', qos)
        self.states = []
        self.active = []
        self.node.create_subscription(
            TrackStateArray, 'tracks/state', self.states.append, qos)
        self.node.create_subscription(
            Detection2DArray, 'tracks', self.active.append, qos)

        directory = Path(get_package_prefix('univision_ros')) / 'lib/univision_ros'
        self.process = subprocess.Popen([
            directory / 'tracking_node', '--ros-args', '-p', 'max_missing:=1'])
        self.addCleanup(_stop, self.process)
        deadline = time.monotonic() + 10
        while not (self.inputs.get_subscription_count()
                   and self.node.count_publishers('tracks/state')
                   and self.node.count_publishers('tracks')):
            self.assertIsNone(self.process.poll())
            self.assertLess(time.monotonic(), deadline, '跟踪节点发现超时')
            rclpy.spin_once(self.node, timeout_sec=0.05)
        # 图发现可能略早于 Best Effort 端点匹配，不重发任何测试帧。
        time.sleep(0.35)

    def _advance(self, sequence, x, expected, session=1):
        """只在两路结果均匹配本帧后才允许发送下一帧。"""
        _, batch = _fixture()
        batch.key.session_id = session
        batch.key.sequence = sequence
        batch.key.timestamp_ns = sequence * 100000000
        batch.boxes.header.frame_id = 'front_optical'
        batch.boxes.header.stamp.sec = session
        batch.boxes.header.stamp.nanosec = sequence
        if x is None:
            batch.boxes.detections.clear()
        else:
            batch.boxes.detections[0].bbox.center.position.x = float(x)
        self.inputs.publish(batch)
        deadline = time.monotonic() + 3
        while not (self.states and self.active):
            self.assertIsNone(self.process.poll())
            self.assertLess(time.monotonic(), deadline,
                            f'等待会话 {session} 第 {sequence} 帧超时')
            rclpy.spin_once(self.node, timeout_sec=0.05)

        self.assertEqual(len(self.states), 1)
        self.assertEqual(len(self.active), 1)
        state = self.states.pop()
        legacy = self.active.pop()
        self.assertEqual(state.key, batch.key)
        self.assertEqual(state.header, batch.boxes.header)
        self.assertEqual(legacy.header, state.header)
        self.assertEqual(len(legacy.detections), int(expected == TrackState.ACTIVE))
        if expected is None:
            self.assertEqual(len(state.tracks), 0)
            return None
        self.assertEqual(len(state.tracks), 1)
        track = state.tracks[0]
        self.assertEqual(track.state, expected)
        self.assertEqual(track.last_detection.id, str(track.path.track_id))
        if expected == TrackState.ACTIVE:
            self.assertEqual(track.last_detection.header, state.header)
            self.assertEqual(legacy.detections[0].id, track.last_detection.id)
            self.assertEqual(legacy.detections[0].bbox, track.last_detection.bbox)
            self.assertEqual(track.last_detection.bbox.center.position.x, x)
        else:
            self.assertEqual(track.last_detection.header, Header())
        return track

    def test_loss_recovery_removal_and_reconnect(self):
        # 1. 一个空帧不结束轨迹，空帧不能扩展路径或延长观测时间。
        first = self._advance(1, 50, TrackState.ACTIVE)
        lost = self._advance(2, None, TrackState.LOST)
        self.assertEqual(lost.path, first.path)
        self.assertEqual(lost.duration_ns, 0)
        self.assertEqual(lost.last_detection.bbox, first.last_detection.bbox)
        recovered = self._advance(3, 52, TrackState.ACTIVE)
        self.assertEqual(recovered.path.track_id, first.path.track_id)
        self.assertEqual(list(recovered.path.xy), [50, 50, 52, 50])
        self.assertEqual(recovered.duration_ns, 200000000)

        # 2. 连续缺失两帧超过上限，仅在越界帧发送一次移除记录。
        for seq, expected in ((4, TrackState.LOST), (5, TrackState.REMOVED)):
            track = self._advance(seq, None, expected)
            self.assertEqual(track.path, recovered.path)
            self.assertEqual(track.duration_ns, recovered.duration_ns)
            self.assertEqual(track.last_detection.bbox, recovered.last_detection.bbox)
        self._advance(6, None, None)
        fresh = self._advance(7, 52, TrackState.ACTIVE)
        self.assertNotEqual(fresh.path.track_id, first.path.track_id)

        # 3. 重连后序号和采集时间回退，从同一位置开始也应重建轨迹。
        reset = self._advance(1, 52, TrackState.ACTIVE, session=2)
        self.assertEqual(reset.path.track_id, first.path.track_id)
        self.assertEqual(list(reset.path.xy), [52, 50])
        self.assertEqual(reset.duration_ns, 0)


if __name__ == '__main__':
    unittest.main()
