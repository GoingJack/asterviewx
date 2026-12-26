"""Decode the outputs of asterviewx_soak independently with PyAV and NumPy."""

from pathlib import Path
import argparse

import av
import numpy as np


def require(condition, message):
    if not condition:
        raise ValueError(message)


def video_events(path):
    flashes = []
    previous = -1
    previous_white = False
    with av.open(str(path)) as f:
        video = f.streams.video[0]
        require(video.codec_context.name == "h264", f"{path}: expected H.264")
        for frame in f.decode(video=0):
            t = float(frame.pts * frame.time_base)
            require(t > previous, f"{path}: non-monotonic video at {t:.3f}s")
            previous = t
            white = np.frombuffer(frame.planes[0], np.uint8, count=64).mean() > 170
            if white and not previous_white:
                flashes.append(t)
            previous_white = white
        require(previous > 599.8, f"{path}: missing final video frame")
    return np.asarray(flashes)


def audio_events(path):
    onsets = [[], []]
    previous = [-1.0, -1.0]
    end = 0
    with av.open(str(path)) as f:
        audio = f.streams.audio[0]
        require(audio.codec_context.name == "aac", f"{path}: expected AAC")
        for frame in f.decode(audio=0):
            data = frame.to_ndarray()
            require(data.shape[0] == 2 and frame.sample_rate == 48000,
                    f"{path}: expected 48 kHz stereo")
            t = float(frame.pts * frame.time_base)
            require(abs(t - end) < 0.025, f"{path}: audio discontinuity at {t:.3f}s")
            end = t + frame.samples / frame.sample_rate
            for ch in range(2):
                # Ignore AAC pre-echo and isolated electrical noise.
                active = np.flatnonzero(np.abs(data[ch]) > 0.08)
                if len(active) >= 12:
                    first = t + active[0] / frame.sample_rate
                    if first - previous[ch] > 0.5:
                        onsets[ch].append(first)
                    previous[ch] = t + active[-1] / frame.sample_rate
    require(abs(end - 600) < 0.15, f"{path}: audio ends at {end:.3f}s")
    return np.asarray(onsets[0]), np.asarray(onsets[1])


def check_timing(path, target, sound):
    with av.open(str(path)) as f:
        duration = f.duration / av.time_base
        require(len(f.streams.video) == 1 and len(f.streams.audio) == int(sound),
                f"{path}: incorrect number of tracks")
        require(abs(duration - target) <= 1, f"{path}: duration {duration:.3f}s")
        if not sound:
            times = [float(frame.pts * frame.time_base) for frame in f.decode(video=0)]
            require(times and times[0] < 0.1 and times[-1] >= target - 1,
                    f"{path}: missing first or last frame")
            require(all(b > a for a, b in zip(times, times[1:])),
                    f"{path}: duplicate or decreasing timestamps")
        print(f"{path.name}: {duration:.4f}s")


def main(folder, timing_only=False):
    for name in ("static", "motion", "stall"):
        for ext in ("mp4", "gif"):
            check_timing(folder / f"{name}.{ext}", 60, False)
    if timing_only:
        return
    path = folder / "sync.mp4"
    check_timing(path, 600, True)
    flashes = video_events(path)
    # The three second pause at 120s removes the flash at wall time 121s.
    expected = np.r_[np.arange(1, 120, 5), np.arange(126, 603, 5) - 3]
    require(len(flashes) == len(expected), f"{len(flashes)} flashes, expected {len(expected)}")
    require(np.max(abs(flashes - expected)) <= 0.15, "Incorrect recording pause or clock drift")
    for name, sounds in zip(("system", "mic"), audio_events(path)):
        require(len(sounds) == len(flashes), f"{name}: {len(sounds)} bursts, {len(flashes)} flashes")
        diff = abs(sounds - flashes) * 1000
        print(f"{name}: {len(diff)} pairs, first {diff[0]:.2f} ms, "
              f"last {diff[-1]:.2f} ms, max {diff.max():.2f} ms")
        require(diff.max() <= 150, f"{name}: audio/video drift exceeds 150 ms")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--timing-only", action="store_true")
    args = parser.parse_args()
    main(args.folder, args.timing_only)
