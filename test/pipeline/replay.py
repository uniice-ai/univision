"""使用固定的公交车样例核对多路输入隔离、事件去重与失败回收。"""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def run(binary, config, expected_success):
    """在隔离目录运行，单路失败时不得遗留后台工作线程。"""
    Path('case.yaml').write_text(config, encoding='utf-8')
    result = subprocess.run(
        [binary, 'case.yaml'], capture_output=True, text=True, timeout=30,
        check=False)
    output = result.stdout + result.stderr
    if (result.returncode == 0) != expected_success or result.returncode < 0:
        raise RuntimeError(f'unexpected exit {result.returncode}: {output}')
    return output


def check_events(lines, cameras, sequence, timestamp_ns):
    """按相机核对事件，允许多路写入顺序交错，禁止同一轨迹重复触发。"""
    expected = {
        'session_id': 1, 'sequence': sequence, 'timestamp_ns': timestamp_ns,
        'clock_domain': 1, 'rule_id': 1, 'name': 'person',
        'event_type': 3, 'severity': 2, 'class_id': 0, 'class_name': 'pedestrian',
    }
    tracks = {camera: set() for camera in cameras}
    for line in lines:
        event = json.loads(line)
        if not isinstance(event, dict):
            raise RuntimeError(f'expected JSON event: {line}')
        for field, value in expected.items():
            if type(event.get(field)) is not type(value) or event[field] != value:
                raise RuntimeError(f'invalid {field}: {event}')
        camera = event.get('camera_id')
        track = event.get('track_id')
        score = event.get('confidence')
        if (type(camera) is not int or camera not in tracks or
                type(track) is not int or track <= 0 or track in tracks[camera] or
                type(score) not in (int, float) or not 0.25 <= score <= 1):
            raise RuntimeError(f'invalid track or confidence: {event}')
        tracks[camera].add(track)
    if any(len(ids) != 3 for ids in tracks.values()):
        raise RuntimeError(f'expected three unique tracks per camera: {tracks}')


def verify(binary, root, backend, cuda="OFF"):
    """每路使用同一序号，预期产生互不干扰的轨迹和图片。"""
    model = 'yolov8n.engine' if backend == 'tensorrt' else 'yolov8n.onnx'
    header = 'logging: {level: debug, file: {enabled: false}}\nchannels:\n'
    channel = f"""
  - id: CAMERA
    file: '{root}/dataset/images/bus.jpg'
    backend: {backend}
    model: '{root}/model/{model}'
    snapshot: CAMERA.jpg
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
    first = channel.replace('CAMERA', '7')
    second = channel.replace('CAMERA', '8')
    # 1. 未完整通过初始化时不能让已就绪的第一路写输出。
    run(binary, header + first + first, False)
    invalid = second.replace("name: person",
                            "name: person\n          trigger: {consecutive_frame: 3}")
    run(binary, header + first + invalid, False)
    for setting in ("preprocess: invalid", "preprocess: []", "score_threshold: -0.1", "iou_threshold: 1.1",
                    "score_threshold: wrong", "max_missing: -1", "max_missing: invalid"):
        run(binary, header + first + "    " + setting + "\n", False)
    run(binary, header + first + second.replace(model, 'missing.onnx'), False)
    if Path('7.jpg').exists():
        raise RuntimeError('started a channel before validation completed')

    # 2. 两路同时回放，检查精确帧键、人数以及原图尺寸下的绘制一致性。
    output = run(binary, header + first + second, True)
    for camera in (7, 8):
        prefix = f'camera={camera} session=1 seq=0'
        if output.count(prefix + ' detections=5 tracks=4') != 1:
            raise RuntimeError(output)
        events = [line for line in output.splitlines()
                  if prefix in line and 'rule=1 track=' in line]
        if len(events) != 3 or len(set(line.split('track=')[-1]
                                        for line in events)) != 3:
            raise RuntimeError(output)
    image = Path('7.jpg').read_bytes()
    if not image or image != Path('8.jpg').read_bytes():
        raise RuntimeError('rendering mismatch')

    # 同一引擎的两路预处理独立选择，插值舍入可能导致画面像素差异。
    cpu = first + "    preprocess: cpu\n"
    gpu = second + "    preprocess: cuda\n"
    enabled = cuda.upper() in ("ON", "1", "TRUE", "YES")
    mixed = run(binary, header + cpu + gpu, enabled)
    if enabled and mixed.count("detections=5 tracks=4") != 2:
        raise RuntimeError(mixed)
    if not enabled:
        run(binary, header + cpu, True)

    # 日志静默时仍须写出两路事件。使用非默认属性，检查类别映射和数值类型。
    event_header = 'event_output: {path: events.jsonl, capacity: 128}\n'
    quiet = header.replace('level: debug', 'level: error')
    event_channel = channel.replace(
        '    rules:\n', '    rules:\n      classes: {pedestrian: 0}\n', 1)
    event_channel = event_channel.replace(
        'name: person', 'name: person\n          event_type: 3\n          severity: 2')
    camera7 = event_channel.replace('CAMERA', '7')
    camera8 = event_channel.replace('CAMERA', '8')
    for invalid_header in (
            event_header.replace('128', '0'),
            event_header.replace('.jsonl', '.txt'),
            event_header.replace('128', '128, unknown: true')):
        run(binary, invalid_header + quiet + camera7, False)
    run(binary, event_header.replace('events.jsonl', 'absent/events.jsonl') +
        quiet + camera7, False)
    filtered = header.replace('level: debug', 'level: debug, modules: {event: error}')
    output = run(binary, event_header + filtered + camera7 + camera8, True)
    if 'rule=1 track=' in output or 'processed=1 dropped=0' not in output:
        raise RuntimeError('event module log filter not isolated from pipeline')
    event_file = Path('events.jsonl')
    original = event_file.read_bytes()
    if not original.endswith(b'\n'):
        raise RuntimeError('expected newline-terminated JSONL')
    check_events(original.splitlines(), (7, 8), 0, 0)

    # 同一画面内左区有两名高分行人，右区只有一名。若误用全图计数会多报。
    profile = (Path(root) / 'config/region-count.yaml').read_text(encoding='utf-8')
    profile = profile.replace('dataset/images/', f'{root}/dataset/images/')
    profile = profile.replace('backend: onnx', f'backend: {backend}')
    profile = profile.replace('model/yolov8n.onnx', f'{root}/model/{model}')
    Path('build').mkdir(exist_ok=True)
    run(binary, profile, True)
    events = Path('build/region-count.jsonl').read_text(encoding='utf-8').splitlines()
    if len(events) != 1:
        raise RuntimeError(f'unexpected regional events: {events}')
    event = json.loads(events[0])
    expected = {'rule_id': 101, 'name': 'left_crowd', 'track_id': 0,
                'class_id': -1, 'camera_id': 0, 'sequence': 0}
    if any(event.get(key) != value for key, value in expected.items()):
        raise RuntimeError(f'incorrect regional count event: {event}')

    # 3. 仅消费目录当前层，两张有效图片连续编号。子目录不参与。
    sample = Path(root) / 'dataset/images/bus.jpg'
    images = Path('images')
    (images / 'nested').mkdir(parents=True)
    for path in ('B.JPG', 'a.jpg', 'nested/ignored.jpg'):
        (images / path).write_bytes(sample.read_bytes())
    (images / 'bad.png').write_bytes(b'broken')
    (images / 'notes.txt').write_text('ignored', encoding='utf-8')
    legacy = f"file: '{sample}'"
    directory = first.replace(legacy, 'source: {type: directory, path: images}')
    output = run(binary, header + directory, True)
    if ('camera=7 processed=2 dropped=0' not in output or
            'camera=7 skipped_images=1' not in output or
            'seq=1 detections=5 tracks=4' not in output):
        raise RuntimeError(output)

    # 4. 本地 MJPEG 必须读完整段，不能只解码第一个 JPEG。
    Path('sequence.mjpeg').write_bytes(sample.read_bytes() * 3)
    video = first.replace(legacy, 'source: {type: video, path: sequence.mjpeg}')
    output = run(binary, header + video, True)
    if ('camera=7 processed=3 dropped=0' not in output or
            'seq=2 detections=5 tracks=4' not in output):
        raise RuntimeError(output)
    run(binary, header + directory + '    device: /dev/video0\n', False)
    for setting in ("gain: 0", "exposure_100us: 50"):
        run(binary, header + directory + "    " + setting + "\n", False)
    run(binary, header + directory.replace('directory', 'invalid'), False)
    run(binary, header + directory.replace('path: images', 'path: absent'), False)

    # 5. 有效的连续确认配置只在第三帧产生事件，第四帧不重复。
    Path('sequence.mjpeg').write_bytes(sample.read_bytes() * 4)
    # 复用已有的连续确认回放，验证重启后原有字节不变，新事件追加在末尾。
    confirmed = camera7.replace(
        legacy, 'source: {type: video, path: sequence.mjpeg}\n    fps: 30')
    confirmed = confirmed.replace(
        'name: person', 'name: person\n          trigger: {consecutive_frames: 3}')
    output = run(binary, event_header + header + confirmed, True)
    events = [line for line in output.splitlines() if 'rule=1 track=' in line]
    if (len(events) != 3 or any('session=1 seq=2 ' not in line for line in events)
            or 'processed=4 dropped=0' not in output):
        raise RuntimeError(output)
    appended = event_file.read_bytes()
    if not appended.startswith(original) or not appended.endswith(b'\n'):
        raise RuntimeError('event output did not append complete JSONL records')
    check_events(appended[len(original):].splitlines(), (7,), 2, 66666666)

    # 6. 快照编码器缺失或目录不可写均不能中断本路和相邻通道。
    for path in ('missing/out.jpg', 'unsupported.invalid'):
        peer = Path('peer.jpg')
        peer.unlink(missing_ok=True)
        failed = directory.replace('7.jpg', path)
        healthy = second.replace('8.jpg', str(peer))
        output = run(binary, header + failed + healthy, True)
        if (output.count('camera=7 snapshot failed') != 1 or
                'camera=7 processed=2 dropped=0' not in output or
                'camera=7 session=1 seq=1 detections=5 tracks=4' not in output or
                'camera=8 processed=1 dropped=0' not in output or
                peer.read_bytes() != image):
            raise RuntimeError(output)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir='.') as work:
        previous = Path.cwd()
        try:
            os.chdir(work)
            verify(*sys.argv[1:])
        finally:
            os.chdir(previous)
