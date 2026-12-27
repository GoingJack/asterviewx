"""Create local, silent test patterns for optional decoder and player integration tests."""
import argparse
from pathlib import Path
import subprocess


def generate(folder, ffmpeg):
    folder.mkdir(parents=True, exist_ok=True)
    subtitle = folder / "外挂字幕.srt"
    subtitle.write_text("1\n00:00:00,050 --> 00:00:14,500\nAsterViewX test subtitle\n", encoding="utf-8")

    def run(*args):
        subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-y", *args], check=True)

    def source(name):
        return ["-f", "lavfi", "-i", name]

    def pattern(name, rate, color, duration, filters=()):
        run(*source(f"color=c={color}:s=320x180:d={duration}:r={rate}"),
            "-vf", ",".join(["drawbox=x=0:y=0:w=50:h=20:color=white:t=fill", *filters]),
            "-c:v", "libx264", "-g", "12", "-pix_fmt", "yuv420p", "-fps_mode", "vfr", str(folder / name))

    # Eight high-contrast luma cells give each encoded frame a readable
    # binary number. Number VFR frames after dropping input frames.
    marker = r"geq=lum='if(lt(Y,20),if(bitand(N,pow(2,floor(X/20))),235,16),lum(X,Y))':cb='cb(X,Y)':cr='cr(X,Y)'"
    pattern("红色.mp4", 60, "red", 20)
    pattern("蓝色.mp4", 30, "blue", 20)
    # The pinned whisper.cpp archive includes this public speech excerpt.
    # Exercise resampling, a delayed soundtrack, and Unicode paths together.
    samples = Path(__file__).resolve().parents[1] / "third_party/speech"
    audio = next(samples.glob("whisper.cpp-*/samples/jfk.wav"), None)
    if audio:
        run("-i", str(folder / "蓝色.mp4"), "-itsoffset", "2", "-i", str(audio),
            "-map", "0:v", "-map", "1:a", "-c:v", "copy", "-c:a", "aac", "-ar", "48000",
            "-ac", "2", str(folder / "语音.mp4"))
        run("-i", str(audio), "-af", "apad=whole_dur=32,aloop=loop=1:size=512000",
            "-t", "44", "-c:a", "flac", str(folder / "two-clips.flac"))
        # A silent default track and a non-default speech track with interference.
        run(*source("anullsrc=r=16000:cl=mono:d=12"), "-i", str(audio),
            *source("sine=frequency=260:sample_rate=16000:duration=12"),
            "-filter_complex", "[1:a][2:a]amix=inputs=2:duration=first:weights=1 0.25[voice]",
            "-map", "0:a", "-map", "[voice]", "-disposition:a:0", "default",
            "-disposition:a:1", "0", "-metadata:s:a:1", "title=Speech",
            "-c:a", "flac", str(folder / "voice-track.mka"))
    pattern("numbered.mp4", 60, "purple", 4, [marker])
    pattern("vfr.mp4", 60, "green", 2, [r"select=not(mod(n\,4))+eq(mod(n\,4)\,1)", marker])
    # A long timeline without requiring a large or non-redistributable film.
    run(*source("color=c=black:s=192x108:d=7325:r=1"), "-c:v", "libx264",
        "-g", "30", "-preset", "ultrafast", str(folder / "long.mp4"))
    run("-display_rotation", "90", "-i", str(folder / "蓝色.mp4"), "-c", "copy",
        str(folder / "rotated.mp4"))
    run(*source("testsrc2=size=320x180:duration=20:rate=24"),
        *source("anullsrc=channel_layout=stereo:sample_rate=48000:duration=20"),
        "-i", str(subtitle), "-map", "0:v", "-map", "1:a", "-map", "1:a", "-map", "2:s",
        "-metadata:s:a:0", "language=eng", "-metadata:s:a:1", "language=fra",
        "-c:v", "libx264", "-c:a", "aac", "-c:s", "srt", str(folder / "tracks.mkv"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("folder", type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()
    generate(args.folder, args.ffmpeg)
