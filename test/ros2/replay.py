"""在 ROS 2 Humble 中用固定的 bus.jpg 和 YOLOv8n 验证四节点独立进程。"""

import array
import ctypes
import os
from pathlib import Path
import subprocess
import tempfile
import time
import unittest

from ament_index_python.packages import get_package_prefix
import numpy as np
import rclpy
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import Image
from univision_msgs.msg import EventTrigger, Frame
from vision_msgs.msg import Detection2DArray

# 单张 BGR 图约 2.5 MiB，固定使用同一容器内的 Fast DDS 共享内存，
# 避免大消息通过 Best Effort 分片发送时整帧丢失。
_FAST_DDS = """
<profiles xmlns="http://www.eprosima.com/XMLSchemas/fastRTPS_Profiles">
  <transport_descriptors>
    <transport_descriptor>
      <transport_id>large</transport_id>
      <type>SHM</type>
      <segment_size>8388608</segment_size>
    </transport_descriptor>
  </transport_descriptors>
  <participant profile_name="large_images" is_default_profile="true">
    <rtps>
      <userTransports><transport_id>large</transport_id></userTransports>
      <useBuiltinTransports>false</useBuiltinTransports>
    </rtps>
  </participant>
</profiles>
"""


def _read_bgr(path):
    """调用容器已有的 GdkPixbuf 解码，不依赖 Python OpenCV 绑定。"""
    library = ctypes.CDLL('libgdk_pixbuf-2.0.so.0')
    library.gdk_pixbuf_new_from_file.restype = ctypes.c_void_p
    ptr = library.gdk_pixbuf_new_from_file(os.fsencode(path), None)
    if not ptr:
        raise ValueError(f'无法读取 {path}')
    image = ctypes.c_void_p(ptr)
    try:
        height = library.gdk_pixbuf_get_height(image)
        width = library.gdk_pixbuf_get_width(image)
        channels = library.gdk_pixbuf_get_n_channels(image)
        stride = library.gdk_pixbuf_get_rowstride(image)
        library.gdk_pixbuf_get_pixels.restype = ctypes.c_void_p
        pixels = library.gdk_pixbuf_get_pixels(image)
        length = (height - 1) * stride + width * channels
        rgb = np.ndarray((height, width, channels), dtype=np.uint8,
                         buffer=ctypes.string_at(pixels, length),
                         strides=(stride, channels, 1))
        return rgb[:, :, 2::-1].copy()
    finally:
        library.g_object_unref.restype = None
        library.g_object_unref(image)


def _stop(process):
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise


class ReplayTest(unittest.TestCase):

    def test_bus(self):
        # 1. 用真实 JPEG 构造唯一采集键，替代相机节点，不接触设备。
        bgr = _read_bgr('dataset/images/bus.jpg')
        frame = Frame()
        frame.key.session_id = 1
        frame.key.sequence = 1
        frame.key.clock_domain = 3
        frame.key.timestamp_ns = 5000000000
        frame.image.header.frame_id = 'front_optical'
        frame.image.header.stamp.sec = 5
        frame.image.encoding = 'bgr8'
        frame.image.height, frame.image.width = bgr.shape[:2]
        frame.image.step = frame.image.width * 3
        frame.image.data = array.array('B', bgr.tobytes())

        # 2. 等待所有输出和中间边的 DDS 发现，避免丢失首帧。
        profile = tempfile.NamedTemporaryFile(
            mode="w", suffix=".xml", dir="build/ros2")
        self.addCleanup(profile.close)
        profile.write(_FAST_DDS)
        profile.flush()
        os.environ["FASTRTPS_DEFAULT_PROFILES_FILE"] = profile.name
        os.environ["RMW_IMPLEMENTATION"] = "rmw_fastrtps_cpp"
        os.environ['ROS_LOCALHOST_ONLY'] = '1'
        rclpy.init()
        self.addCleanup(rclpy.shutdown)
        node = rclpy.create_node('univision_replay')
        self.addCleanup(node.destroy_node)
        frames = node.create_publisher(Frame, 'internal/frames',
                                       qos_profile_sensor_data)
        images, events, detections, tracks = [], [], [], []
        outputs = [
            (Image, 'image_annotated', images, qos_profile_sensor_data),
            (EventTrigger, '/univision/event/trigger', events, 50),
            (Detection2DArray, 'detections', detections, qos_profile_sensor_data),
            (Detection2DArray, 'tracks', tracks, qos_profile_sensor_data),
        ]
        for message, topic, results, qos in outputs:
            node.create_subscription(message, topic, results.append, qos)

        directory = Path(get_package_prefix('univision_ros')) / 'lib/univision_ros'
        rules = ('{regions: {left: [[0,0],[400,0],[400,1080],[0,1080]]}, '
                 'events: [{id: 1, name: person, conditions: {operator: AND, '
                 'rules: [{type: class_filter, classes: [0]}, '
                 '{type: object_appear}]}}, '
                 '{id: 2, name: crowd, conditions: {operator: AND, '
                 'rules: [{type: class_filter, classes: [0]}, '
                 '{type: object_count, region: left, minimum: 2}]}}, '
                 '{id: 3, name: overflow, conditions: {operator: AND, '
                 'rules: [{type: class_filter, classes: [0]}, '
                 '{type: object_count, region: left, minimum: 3}]}}]}')
        parameters = {
            'detection': ['--ros-args', '-p', 'model:=model/yolov8n.onnx',
                          '-p', 'preprocess:=cpu'],
            'tracking': ['--ros-args', '-p', f"rules:='{rules}'"],
            'visualization': [],
            'event': [],
        }
        for name, options in parameters.items():
            process = subprocess.Popen([directory / f'{name}_node', *options])
            self.addCleanup(_stop, process)

        deadline = time.monotonic() + 20
        while not (frames.get_subscription_count() == 2 and
                   all(node.count_publishers(topic) for _, topic, _, _ in outputs)
                   and all(node.count_subscribers('internal/' + topic)
                           for topic in ('events', 'tracks', 'detections'))):
            self.assertLess(time.monotonic(), deadline, '节点发现超时')
            rclpy.spin_once(node, timeout_sec=0.1)

        # 3. 只发布一次，分别验证原图坐标系、事件与轨迹关联、绘制结果。
        frames.publish(frame)
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            rclpy.spin_once(node, timeout_sec=0.1)
        self.assertEqual(len(detections), 1)
        self.assertEqual(len(tracks), 1)
        self.assertEqual(len(images), 1)
        for message in (detections[0], tracks[0], images[0]):
            self.assertEqual(message.header, frame.image.header)
        self.assertEqual(len(detections[0].detections), 5)
        self.assertEqual(len(tracks[0].detections), 4)
        people = {track.id for track in tracks[0].detections
                  if track.results[0].hypothesis.class_id == '0'}
        self.assertEqual(len(people), 3)
        self.assertEqual(len(events), 4)
        self.assertEqual(len({event.event_id for event in events}), 4)
        for event in events:
            self.assertEqual(event.key, frame.key)
        individuals = [event for event in events if event.event_name == 'person']
        self.assertEqual({event.track_ids[0] for event in individuals}, people)
        # 左区只有两人。纯计数消息不能关联任一条个人轨迹。
        crowds = [event for event in events if event.event_name == 'crowd']
        self.assertEqual(len(crowds), 1)
        self.assertEqual(crowds[0].rule_id, '2')
        self.assertFalse(crowds[0].track_ids)
        self.assertFalse(crowds[0].class_names)
        self.assertEqual(len(images[0].data), len(frame.image.data))
        self.assertNotEqual(images[0].data, frame.image.data)
        print('bus.jpg: 5 detections, 4 tracks, 3 person events, 1 crowd event, 1 annotated image')


if __name__ == '__main__':
    unittest.main()
