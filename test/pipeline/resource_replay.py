"""在 Linux 测试容器中采样重复 MJPEG 回放的 RSS、延迟及丢帧。"""

import argparse
from pathlib import Path
import subprocess
import tempfile
import time


def sample_rss(pid):
    """进程退出时 proc 条目可能已被回收。"""
    try:
        for line in Path(f"/proc/{pid}/status").read_text().splitlines():
            if line.startswith("VmRSS:"):
                return int(line.split()[1])
    except ProcessLookupError:
        return None
    except FileNotFoundError:
        return None
    return None


def run(args, work):
    # 1. 复用同一压缩帧，防止重新编码改变检测结果。
    image = Path("dataset/images/bus.jpg").read_bytes()
    with (work / "sequence.mjpeg").open("wb") as stream:
        for _ in range(args.frames):
            stream.write(image)
    config = Path("config/replay.yaml").read_text()
    config = config.replace("dataset/images/bus.jpg", str(work / "sequence.mjpeg"))
    config = config.replace("build/annotated.jpg", str(work / "output.jpg"))
    if args.backend == "tensorrt":
        config = config.replace("backend: onnx", "backend: tensorrt")
        config = config.replace("yolov8n.onnx", "yolov8n.engine")
    profile = work / "channel.yaml"
    profile.write_text(config)

    # 2. 文件接收日志，避免管道塞满阻塞被测进程。
    log = work / "replay.log"
    samples = []
    with log.open("w") as output, subprocess.Popen(
        [args.binary, profile], stdout=output, stderr=subprocess.STDOUT
    ) as process:
        deadline = time.monotonic() + args.timeout
        try:
            while process.poll() is None:
                if time.monotonic() >= deadline:
                    raise TimeoutError("resource replay timed out")
                rss = sample_rss(process.pid)
                if rss is not None:
                    samples.append(rss)
                time.sleep(0.1)
        finally:
            if process.poll() is None:
                process.kill()
    # 3. 固定画面应只触发一次三人出现，逐帧检测和跟踪计数不变。
    text = log.read_text()
    if (process.returncode or not samples or
            f"processed={args.frames} dropped=0" not in text or
            text.count("detections=5 tracks=4 ") != args.frames or
            text.count("rule=1 track=") != 3 or
            not (work / "output.jpg").is_file()):
        raise RuntimeError(text[-1500:])
    for line in text.splitlines():
        if "samples=" in line or "processed=" in line:
            print(line)
    print(f"rss_samples={len(samples)} median_time_kib={samples[len(samples)//2]} "
          f"last_kib={samples[-1]} peak_sample_kib={max(samples)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("backend", choices=["onnx", "tensorrt"])
    parser.add_argument("--binary", default="deploy/univision/bin/univision")
    parser.add_argument("--frames", type=int, default=600)
    parser.add_argument("--timeout", type=int, default=300)
    args = parser.parse_args()
    if args.frames <= 0 or args.timeout <= 0:
        parser.error("frames and timeout must be positive")
    Path("univsion_test").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir="univsion_test") as work:
        run(args, Path(work))


if __name__ == "__main__":
    main()
