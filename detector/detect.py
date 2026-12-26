# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline mouth bounding-box detector, packaged into a Windows executable."""
import argparse
import json
import math
import sys
from pathlib import Path

import cv2
import mediapipe as mp
from mediapipe.tasks.python import BaseOptions, vision

LIPS = (61, 146, 91, 181, 84, 17, 314, 405, 321, 375, 291, 409, 270, 269, 267, 0, 37, 39, 40, 185)


def detect(video: str, model: Path, samples: int, margin: int) -> dict:
    if not (1 <= samples <= 120 and 0 <= margin <= 300):
        raise ValueError("Samples must be between 1 and 120; margin between 0 and 300 px")
    capture = cv2.VideoCapture(video)
    try:
        count = int(capture.get(cv2.CAP_PROP_FRAME_COUNT))
        width, height = int(capture.get(3)), int(capture.get(4))
        if min(count, width, height) <= 0:
            raise ValueError("Cannot read video or frame count")
        points = []
        missed = []
        recovered = []
        stride = max(1, count // samples)
        offset = max(1, stride // 4)
        options = vision.FaceLandmarkerOptions(base_options=BaseOptions(model_asset_path=str(model)), num_faces=1)
        with vision.FaceLandmarker.create_from_options(options) as landmark:
            for index in range(samples):
                frame = min(count - 1, int((index + 0.5) * count / samples))
                valid = False
                # A failed sample is retried at two neighbouring timestamps.
                for candidate in dict.fromkeys((frame, max(0, frame - offset), min(count - 1, frame + offset))):
                    capture.set(cv2.CAP_PROP_POS_FRAMES, candidate)
                    ok, image = capture.read()
                    if not ok:
                        continue
                    rgb = cv2.cvtColor(image, cv2.COLOR_BGR2RGB)
                    result = landmark.detect(mp.Image(image_format=mp.ImageFormat.SRGB, data=rgb))
                    if not result.face_landmarks:
                        continue
                    landmarks = result.face_landmarks[0]
                    lip = [(landmarks[j].x * width, landmarks[j].y * height) for j in LIPS]
                    x = [p[0] for p in lip]
                    y = [p[1] for p in lip]
                    lip_width, lip_height = max(x) - min(x), max(y) - min(y)
                    # Reject non-finite/out-of-frame landmarks and degenerate mouth geometry.
                    if not all(math.isfinite(v) for p in lip for v in p):
                        continue
                    if min(x) < -1 or max(x) > width + 1 or min(y) < -1 or max(y) > height + 1:
                        continue
                    if not (width * .012 <= lip_width <= width * .50 and
                            height * .006 <= lip_height <= height * .50):
                        continue
                    points.extend(lip)
                    valid = True
                    if candidate != frame:
                        recovered.append(frame)
                    break
                if not valid:
                    missed.append(frame)
        successes = samples - len(missed)
        minimum = max(1, math.ceil(samples * .60))
        if successes < minimum:
            raise ValueError(f"Only {successes}/{samples} valid mouth detections; need at least {minimum}")
        x = max(0, math.floor(min(p[0] for p in points)) - margin)
        y = max(0, math.floor(min(p[1] for p in points)) - margin)
        right = min(width, math.ceil(max(p[0] for p in points)) + margin)
        bottom = min(height, math.ceil(max(p[1] for p in points)) + margin)
        if right <= x or bottom <= y:
            raise ValueError("Invalid mouth bounds")
        return {
            "x": x, "y": y, "width": right - x, "height": bottom - y,
            "samples": samples, "detected": successes, "missed": missed, "recovered": recovered,
            "video_width": width, "video_height": height,
        }
    finally:
        capture.release()


def main() -> int:
    p = argparse.ArgumentParser(description="Detect a fixed mouth rectangle from sampled video frames.")
    p.add_argument("video", help="Original video path")
    p.add_argument("--model", default=None, help="Face Landmarker .task model path")
    p.add_argument("--samples", type=int, default=15)
    p.add_argument("--margin", type=int, default=15)
    p.add_argument("--plain", action="store_true", help="Print x y width height for the OBS plugin")
    args = p.parse_args()
    base = Path(getattr(sys, "_MEIPASS", Path(__file__).parent))
    model = Path(args.model) if args.model else base / "face_landmarker.task"
    result = detect(args.video, model, args.samples, args.margin)
    if args.plain:
        print(result["x"], result["y"], result["width"], result["height"], flush=True)
    else:
        print(json.dumps(result, indent=2))
    if result["missed"]:
        print(f"Warning: missed {len(result['missed'])}/{result['samples']} detections", file=sys.stderr)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:
        print("VideoTuber detector:", e, file=sys.stderr)
        sys.exit(1)
