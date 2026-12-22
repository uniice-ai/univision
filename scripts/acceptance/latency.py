"""在 Humble 接收端逐帧记录图像负载与采集回调到订阅回调的时间差。"""

import argparse
import csv
from pathlib import Path
import time

import rclpy
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import Image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('topic')
    parser.add_argument('seconds', type=int)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    if args.seconds <= 0:
        parser.error('seconds must be positive')
    rclpy.init()
    node = rclpy.create_node('image_latency_probe')
    try:
        with args.output.open('x', newline='') as output:
            writer = csv.writer(output)
            writer.writerow(['elapsed_s', 'stamp_ns', 'delay_ms', 'image_bytes'])
            start = time.monotonic()
            received = 0
            invalid = 0

            def record(image):
                nonlocal received, invalid
                # 发送端 Header 和接收端均使用 ROS 系统时间，采样周期用单调时钟。
                now = node.get_clock().now().nanoseconds
                stamp = image.header.stamp
                sent = stamp.sec * 10**9 + stamp.nanosec
                writer.writerow([time.monotonic() - start, sent,
                                 (now - sent) / 1e6, len(image.data)])
                received += 1
                if sent <= 0 or now < sent or not len(image.data):
                    invalid += 1

            node.create_subscription(Image, args.topic, record,
                                     qos_profile_sensor_data)
            while time.monotonic() - start < args.seconds:
                rclpy.spin_once(node, timeout_sec=0.2)
            if not received or invalid:
                raise SystemExit(f'received={received} invalid={invalid}')
    finally:
        node.destroy_node()
        rclpy.shutdown()


if __name__ == '__main__':
    main()
