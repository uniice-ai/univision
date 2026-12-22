"""发送带可解码序号的合成帧与检测，校验 Topic 输出和 RTSP 帧对应。"""

from pathlib import Path
import time

import numpy as np
import rclpy
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import Image
from univision_msgs.msg import Boxes, Frame
from vision_msgs.msg import Detection2DArray

from smoke import _fixture


def _publish(frames, detections, sequence):
    # 每个像素块表示序号的一位，避开框线和文字区域。
    data = np.zeros((240, 320, 3), dtype=np.uint8)
    for bit in range(16):
        if sequence & (1 << bit):
            data[208:224, bit * 16:(bit + 1) * 16] = 255
    frame, result = _fixture()
    frame.key.sequence = sequence
    frame.key.timestamp_ns = sequence * 100000000
    frame.image.header.stamp.nanosec = sequence
    frame.image.width = result.image_width = 320
    frame.image.height = result.image_height = 240
    frame.image.step = 960
    frame.image.data = data.tobytes()
    result.key = frame.key
    result.boxes.header = frame.image.header
    box = result.boxes.detections[0].bbox
    box.center.position.x, box.center.position.y = 160.0, 120.0
    box.size_x = box.size_y = 80.0
    frames.publish(frame)
    detections.publish(result)


def _run(node):
    # 1. 只保留已验证的序号，不缓存图像。
    observed, tracked = set(), set()

    def on_image(image):
        seq = image.header.stamp.nanosec
        pixels = np.frombuffer(image.data, dtype=np.uint8).reshape(240, 320, 3)
        decoded = sum(1 << i for i in range(16) if pixels[216, i*16+8, 0] > 128)
        if decoded != seq or tuple(pixels[120, 120]) != (72, 220, 96):
            raise AssertionError(f'带框图像与来源不一致 {seq}')
        observed.add(seq)

    def on_track(tracks):
        if len(tracks.detections) != 1:
            raise AssertionError('合成单目标跟踪异常')
        tracked.add(tracks.header.stamp.nanosec)

    qos = qos_profile_sensor_data
    frames = node.create_publisher(Frame, 'internal/frames', qos)
    detections = node.create_publisher(Boxes, 'internal/detections', qos)
    node.create_subscription(Image, 'image_annotated', on_image, qos)
    node.create_subscription(Detection2DArray, 'tracks', on_track, qos)
    deadline = time.monotonic() + 20
    while not (frames.get_subscription_count() and detections.get_subscription_count()
               and node.count_subscribers('image_annotated') >= 2
               and node.count_subscribers('internal/tracks')
               and node.count_subscribers('internal/events')
               and node.count_publishers('/diagnostics')):
        if time.monotonic() > deadline:
            raise TimeoutError('节点发现超时')
        rclpy.spin_once(node, timeout_sec=0.05)

    # 2. 保持恒定目标节奏，记录服务中断期间确定已输出的帧号。
    deadline = time.monotonic() + 85
    sequence = 0
    while time.monotonic() < deadline:
        sequence += 1
        next_frame = time.monotonic() + 0.1
        _publish(frames, detections, sequence)
        while time.monotonic() < next_frame:
            rclpy.spin_once(node, timeout_sec=0.01)
        confirmed = observed & tracked
        if confirmed:
            Path('progress.tmp').write_text(str(max(confirmed)))
            Path('progress.tmp').replace('progress')
        if Path('after').exists():
            break
    else:
        raise TimeoutError('媒体客户端恢复超时')

    # 3. RTSP 为有损通道，抽样检查重启前后各三张图均对应实际 Topic。
    decoded = [int(line.split()[1]) for line in Path('decoded').read_text().splitlines()]
    start = int(Path('down').read_text())
    end = int(Path('resume').read_text())
    outage = sorted(seq for seq in confirmed if start < seq <= end)
    if len(decoded) != 6 or not set(decoded) <= confirmed:
        raise AssertionError(f'RTSP 样本未匹配已确认的帧 {decoded}')
    if len(outage) < 10 or outage != list(range(start + 1, end + 1)):
        raise AssertionError(f'停服期间感知中断 {start}..{end}: {outage}')
    print(f'input={sequence} tracks={len(tracked)} annotated={len(observed)} '
          f'offline={start + 1}..{end} decoded={decoded}', flush=True)


if __name__ == '__main__':
    rclpy.init()
    source = rclpy.create_node('synthetic_source')
    try:
        _run(source)
    finally:
        source.destroy_node()
        rclpy.shutdown()
