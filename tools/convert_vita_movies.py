"""Convert extracted Xbox movies for SceAvPlayer. Requires FFmpeg with libx264."""
import argparse
import json
from pathlib import Path
import subprocess
import sys


def convert(src, dest, track):
    info = subprocess.check_output([
        "ffprobe", "-v", "error", "-select_streams", "a",
        "-show_entries", "stream=index", "-of", "json", str(src)
    ])
    audio = json.loads(info)["streams"]
    # Some PAL movies have just one track shared by all languages.
    selected = track if track < len(audio) else 0
    mapping = ["-map", f"0:a:{selected}"] if audio else []
    tmp = dest.with_suffix(".partial.mp4")
    try:
        subprocess.run([
            "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin", "-y",
            "-i", str(src), "-map", "0:v:0", *mapping,
            "-vf", "scale=640:480,setsar=1,fps=30",
            "-c:v", "libx264", "-profile:v", "main", "-level:v", "3.1",
            "-pix_fmt", "yuv420p", "-bf", "0", "-crf", "18",
            "-maxrate", "4M", "-bufsize", "4M", "-c:a", "aac", "-ac", "2",
            "-ar", "48000", "-b:a", "160k", "-movflags", "+faststart", str(tmp)
        ], check=True)
        tmp.replace(dest)
    finally:
        tmp.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Extracted Video directory")
    parser.add_argument("output", type=Path, help="MP4 output directory")
    parser.add_argument("--track", type=int, choices=range(5), default=0,
                        help="0 English, 1 German, 2 French, 3 Spanish, 4 Italian")
    args = parser.parse_args()
    sources = sorted(p for p in args.source.glob("*") if p.is_file() and p.suffix.lower() == ".xmv")
    if not sources:
        parser.error("No XMV files found")
    args.output.mkdir(parents=True, exist_ok=True)
    failed = 0
    for src in sources:
        dest = args.output / (src.stem + ".mp4")
        print(f"{src.name} -> {dest}", flush=True)
        try:
            convert(src, dest, args.track)
        except subprocess.CalledProcessError:
            print(f"Could not convert {src.name}", file=sys.stderr)
            failed += 1
    return int(failed != 0)


if __name__ == "__main__":
    sys.exit(main())
