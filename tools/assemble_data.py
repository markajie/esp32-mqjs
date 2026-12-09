#!/usr/bin/env python3
"""Assemble the littlefs data partition root tree (JS modules + pin config).

  build/data_root/main.js              <- main/js/main.js
  build/data_root/std/js/app.js        <- main/js/app.js
  build/data_root/std/js/modules/*.js  <- main/js/modules/*.js
  build/data_root/std/config/pins.js   <- main/js/config/pins.js

Native hardware modules are built into the firmware; only JS modules, the pin
config and the entry script live on the data partition.
"""
import argparse
import pathlib
import shutil

ROOT = pathlib.Path(__file__).resolve().parent.parent


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--js-dir", default="main/js")
    ap.add_argument("--out", default="build/data_root")
    args = ap.parse_args()

    js = ROOT / args.js_dir
    out = ROOT / args.out
    if out.exists():
        shutil.rmtree(out)
    (out / "std/js/modules").mkdir(parents=True)
    (out / "std/config").mkdir(parents=True)

    shutil.copy(js / "main.js", out / "main.js")
    n = 0
    app = js / "app.js"
    if app.exists():
        shutil.copy(app, out / "std/js/app.js")
        n += 1
    for m in sorted((js / "modules").glob("*.js")):
        shutil.copy(m, out / "std/js/modules" / m.name)
        n += 1
    pins = js / "config" / "pins.js"
    if pins.exists():
        shutil.copy(pins, out / "std/config/pins.js")
    print(f"data root: main.js + {n} JS modules + pins.js -> {out}")


if __name__ == "__main__":
    main()
