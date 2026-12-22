"""逐帧核对完整标注的短场景。只依赖 Python 标准库。"""
import itertools
import json
import math
import sys


def require(ok, message):
    if not ok:
        raise ValueError(message)


def iou(a, b):
    _, _, x, y, w, h = a
    _, _, u, v, s, t = b
    overlap = max(0, min(x + w, u + s) - max(x, u))
    overlap *= max(0, min(y + h, v + t) - max(y, v))
    return overlap / (w * h + s * t - overlap)


def match(expected, actual, stage, identities=None):
    """同类框按 IoU 优先寻找一对一匹配，轨迹号在全片内双向绑定。"""
    require(len(expected) == len(actual),
            f"{stage} count expected={len(expected)} actual={len(actual)}")
    owner = {}

    def assign(i, seen):
        target = expected[i]
        for j in sorted(range(len(actual)), key=lambda j: -iou(target, actual[j])):
            box = actual[j]
            if j in seen or target[1] != box[1] or iou(target, box) < 0.5:
                continue
            if identities is not None:
                if identities.get(box[0], target[0]) != target[0]:
                    continue
                if target[0] in identities.values() and box[0] not in identities:
                    continue
            seen.add(j)
            if j not in owner or assign(owner[j], seen):
                owner[j] = i
                return True
        return False

    for i in range(len(expected)):
        require(assign(i, set()), f"{stage} unmatched object {expected[i][0]}")
    if identities is not None:
        require(len({b[0] for b in actual}) == len(actual), "duplicate track")
        for j, i in owner.items():
            identities[actual[j][0]] = expected[i][0]


def compare(truth, replay):
    identities = {0: 0}
    frames = objects = events = 0
    last_time = -1
    labels = {}
    for seq, (reference, observation) in enumerate(itertools.zip_longest(truth, replay)):
        require(reference and observation, f"frame count mismatch at {seq}")
        gt, got = json.loads(reference), json.loads(observation)
        require(gt["seq"] == got["seq"] == seq, f"wrong frame key at {seq}")
        require(got["timestamp_ns"] > last_time, f"timestamp regression at {seq}")
        last_time = got["timestamp_ns"]
        boxes = gt["boxes"]
        require(len({b[0] for b in boxes}) == len(boxes), f"duplicate id at {seq}")
        for obj, label, x, y, w, h in boxes:
            require(type(obj) is int and obj > 0 and type(label) is int and label >= 0
                    and labels.setdefault(obj, label) == label, f"bad identity at {seq}")
            require(all(math.isfinite(n) for n in (x, y, w, h))
                    and x >= 0 and y >= 0 and w > 0 and h > 0
                    and x + w <= got["width"] and y + h <= got["height"],
                    f"invalid truth rectangle at {seq}")
        match(boxes, got["boxes"], f"A3 frame={seq}")
        match(boxes, got["tracks"], f"A8 frame={seq}", identities)
        predicted = sorted([rule, identities[track]] for rule, track in got["events"])
        require(predicted == sorted(gt["events"]),
                f"A9 frame={seq} expected={gt['events']} actual={predicted}")
        frames += 1
        objects += len(boxes)
        events += len(predicted)
    require(frames >= 2 and objects > len(labels), "no multi-frame object")
    return dict(frames=frames, objects=objects, identities=len(labels), events=events)


if __name__ == "__main__":
    try:
        with open(sys.argv[1], encoding="utf-8") as truth_file, \
                open(sys.argv[2], encoding="utf-8") as actual_file:
            result = compare(truth_file, actual_file)
    except (ValueError, KeyError, TypeError, OSError, IndexError) as exc:
        print(json.dumps({"status": "FAIL", "reason": str(exc)}))
        sys.exit(1)
    print(json.dumps({"status": "PASS", **result}))
