"""使用固定的公交车样例核对多路输入隔离、事件去重与失败回收。"""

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


def verify(binary, root, backend):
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
    for setting in ("score_threshold: -0.1", "iou_threshold: 1.1",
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
    confirmed = video.replace(
        'name: person', 'name: person\n          trigger: {consecutive_frames: 3}')
    output = run(binary, header + confirmed, True)
    events = [line for line in output.splitlines() if 'rule=1 track=' in line]
    if (len(events) != 3 or any('session=1 seq=2 ' not in line for line in events)
            or 'processed=4 dropped=0' not in output):
        raise RuntimeError(output)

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
