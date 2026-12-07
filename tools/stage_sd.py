#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Lays out KaiCheat and cheat files on an SD card (or a folder to copy to one).

    python tools/stage_sd.py SD_ROOT CHEAT_FILE [CHEAT_FILE...] [--tid TID] [--bid BID]

For each cheat file it finds the program ID (TID) and build ID (BID) from
--tid/--bid, from the file name (<BID>.txt), or from the file's header line
("[... TID: 01009AA000FAA000 BID: 03FD1524E17A841C]"), then writes:

    SD_ROOT/kaihen/contents/<TID>/exefs/subsdk9       KaiCheat (build/subsdk9)
    SD_ROOT/kaihen/contents/<TID>/cheats/<BID>.txt    the cheat file
    SD_ROOT/kaihen/config/kaicheat.ini                the default config, if missing
    SD_ROOT/switch/kaicheat-manager/kaicheat-manager.nro   the manager app, if built

With no cheat files, it only copies the manager app (and the config).
"""
import argparse
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODULE = ROOT / "build" / "subsdk9"
MANAGER = ROOT / "build" / "kaicheat-manager.nro"
CONFIG = ROOT / "kaicheat.ini"
HEX16 = re.compile(r"^[0-9A-Fa-f]{16}$")


def identify(path, tid, bid):
    text = path.read_text(encoding="utf-8", errors="replace")
    header = re.search(r"TID:\s*([0-9A-Fa-f]{16}).*?BID:\s*([0-9A-Fa-f]{16})", text)
    if not bid and HEX16.match(path.stem):
        bid = path.stem
    if header:
        tid = tid or header.group(1)
        bid = bid or header.group(2)
    if not tid or not bid:
        sys.exit(f"{path}: cannot tell the TID/BID; pass --tid and --bid")
    return tid.upper(), bid.upper()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("sd_root", type=Path)
    p.add_argument("cheats", type=Path, nargs="*")
    p.add_argument("--tid")
    p.add_argument("--bid")
    p.add_argument("--module-name", default="subsdk9",
                   help="exefs name for KaiCheat (change if a mod already uses subsdk9)")
    args = p.parse_args()

    if not MODULE.exists():
        sys.exit(f"{MODULE} is missing: run make first")
    for cheat in args.cheats:
        tid, bid = identify(cheat, args.tid, args.bid)
        game = args.sd_root / "kaihen" / "contents" / tid
        (game / "exefs").mkdir(parents=True, exist_ok=True)
        (game / "cheats").mkdir(parents=True, exist_ok=True)
        shutil.copyfile(MODULE, game / "exefs" / args.module_name)
        shutil.copyfile(cheat, game / "cheats" / f"{bid}.txt")
        print(f"{tid}: exefs/{args.module_name}, cheats/{bid}.txt")

    if MANAGER.exists():
        app = args.sd_root / "switch" / "kaicheat-manager"
        app.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(MANAGER, app / MANAGER.name)
        print("switch/kaicheat-manager/kaicheat-manager.nro")

    config = args.sd_root / "kaihen" / "config" / "kaicheat.ini"
    if not config.exists():
        config.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(CONFIG, config)
        print("kaihen/config/kaicheat.ini")


if __name__ == "__main__":
    main()
