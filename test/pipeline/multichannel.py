"""生成四路 1080p 离线回放配置并按相机检查处理结果。"""

import json
import re
import subprocess


def prepare(work, generator, backend):
    """四路独立打开同一个只读文件，避免重复存储相同的压缩帧。"""
    image = work / "1080p.jpg"
    subprocess.run([generator, "dataset/images/bus.jpg", image], check=True,
                   timeout=20)
    model = "yolov8n.engine" if backend == "tensorrt" else "yolov8n.onnx"
    config = f"""logging: {{level: debug, file: {{enabled: false}}}}
event_output: {{path: '{work}/events.jsonl', capacity: 128}}
channels:
"""
    for camera in range(4):
        config += f"""  - id: {camera}
    file: '{work}/sequence.mjpeg'
    fps: 30
    backend: {backend}
    model: 'model/{model}'
    rules:
      events:
        - id: 1
          name: person
          conditions:
            operator: AND
            rules:
              - {{type: class_filter, classes: [0]}}
              - {{type: object_appear}}
"""
    (work / "channel.yaml").write_text(config)
    return image.read_bytes()


def verify(work, text, frames):
    """逐路核对序号、最终统计和事件，不能用总帧数抵消某一路的缺帧。"""
    # 1. 四路首帧都应早于任意一路末帧，排除完全串行回放。
    records = re.findall(
        r"camera=(\d+) session=1 seq=(\d+) detections=(\d+) tracks=(\d+)", text)
    order = [int(row[0]) for row in records]
    if len(order) != frames * 4 or set(order) != set(range(4)):
        raise RuntimeError(f"unexpected frame logs: {len(order)}\n{text[-1500:]}")
    if max(order.index(i) for i in range(4)) >= min(
            len(order) - 1 - order[::-1].index(i) for i in range(4)):
        raise RuntimeError("four frame sequences did not overlap")

    # 2. 固定场景要求检测和跟踪计数稳定，按通道检查首次出现事件。
    events = [json.loads(line) for line in
              (work / "events.jsonl").read_text().splitlines()]
    seen = {i: set() for i in range(4)}
    for event in events:
        camera, track = event["camera_id"], event["track_id"]
        if (camera not in seen or event["session_id"] != 1 or
                event["sequence"] != 0 or event["rule_id"] != 1 or
                event["class_id"] != 0 or track <= 0 or track in seen[camera]):
            raise RuntimeError(f"unexpected event: {event}")
        seen[camera].add(track)

    for camera in range(4):
        rows = [row for row in records if int(row[0]) == camera]
        counts = {(int(row[2]), int(row[3])) for row in rows}
        reports = [line for line in text.splitlines()
                   if f"camera={camera} samples=" in line]
        summary = re.findall(rf"camera={camera} processed=(\d+) dropped=(\d+)", text)
        if ([int(row[1]) for row in rows] != list(range(frames)) or
                counts != {(5, 4)} or
                summary != [(str(frames), "0")] or not reports or
                "queue_evicted=0 invalid_order=0 missing_sequence=0" not in reports[-1] or
                len(seen[camera]) != 3 or seen[camera] != seen[0]):
            raise RuntimeError(f"camera={camera} counts={counts} "
                               f"summary={summary} events={seen}")
        print(reports[-1])
        print(f"camera={camera} processed={frames} dropped=0 "
              f"detections/tracks={counts.pop()} events={len(seen[camera])}")
