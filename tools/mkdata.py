#!/usr/bin/env python3
"""Build a littlefs data image for the storage partition.

Geometry matches the esp_littlefs defaults resolved in sdkconfig:
  block 4096, read/prog 128, cache 512, lookahead 128, block_cycles 512.
The image is flashed raw at the storage partition offset (esptool write_flash).
"""
import argparse
import pathlib

from littlefs import LittleFS, UserContextFile


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True, help="directory tree to pack")
    ap.add_argument("--size", required=True, help="partition size (e.g. 0xAE0000)")
    ap.add_argument("--out", default="build/data.img")
    ap.add_argument("--block-size", type=int, default=4096)
    ap.add_argument("--read-size", type=int, default=128)
    ap.add_argument("--prog-size", type=int, default=128)
    ap.add_argument("--cache-size", type=int, default=512)
    ap.add_argument("--lookahead-size", type=int, default=128)
    ap.add_argument("--block-cycles", type=int, default=512)
    args = ap.parse_args()

    size = int(args.size, 0)
    root = pathlib.Path(args.root)
    out = pathlib.Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    with open(out, "wb") as f:
        f.truncate(size)

    fs = LittleFS(
        context=UserContextFile(str(out)),
        mount=False,
        block_size=args.block_size,
        block_count=size // args.block_size,
        read_size=args.read_size,
        prog_size=args.prog_size,
        cache_size=args.cache_size,
        lookahead_size=args.lookahead_size,
        block_cycles=args.block_cycles,
    )
    fs.format()
    fs.mount()
    count = 0
    for p in sorted(root.rglob("*")):
        rel = p.relative_to(root).as_posix()
        if p.is_dir():
            try:
                fs.makedirs(rel)
            except Exception:
                pass
            continue
        parent = rel.rsplit("/", 1)[0] if "/" in rel else ""
        if parent:
            try:
                fs.makedirs(parent)
            except Exception:
                pass
        with fs.open(rel, "wb") as f:
            f.write(p.read_bytes())
        count += 1
    fs.unmount()
    print(f"data image: {count} files, {size} bytes -> {out}")


if __name__ == "__main__":
    main()
