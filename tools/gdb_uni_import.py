#!/usr/bin/env python3
"""Import a Kitserver 6 GDB's kits (uni) into a PES6 port mod, without its GDB level.

    python3 tools/gdb_uni_import.py <GDB dir> <mod dir> [--teams 64,69,...] [--dry-run]

A Kitserver patch keeps its kits as

    GDB/uni/map.txt             <team id>,"<folder>"
    GDB/uni/<folder>/<ga|gb|pa|pb>/{shirt.png|all.png, font.png, numbers..., config.txt}

The port's mods have the same tree one level up (mods/<id>/uni/..., docs/45), so this copies the
teams of the map (all, or those of --teams) keeping the files a kit needs: images, config.txt and
the numbers/palette images the config names (also when they live in the team folder). The game's
own files are never touched.

The kit folder keys (ga/gb/pa/pb and the extra px-*/gx-*) are kept: the port uses ga/gb/pa/pb.
"""
import argparse
import os
import re
import shutil
import sys

SLOTS = ("ga", "gb", "pa", "pb")


def read_map(path):
    """map.txt -> [(team id, folder)], Latin-1 (the Windows files of Kitserver)."""
    out = []
    with open(path, encoding="latin-1") as f:
        for line in f:
            line = line.split("#")[0].strip()
            if not line or not line[0].isdigit():
                continue
            m = re.match(r'(\d+)\s*,\s*"?([^"]+)"?', line)
            if m:
                out.append((int(m.group(1)), m.group(2).strip()))
    return out


def config_refs(cfg_path):
    """The files a config.txt names (relative to the kit folder, Windows path separators)."""
    refs = []
    try:
        lines = open(cfg_path, encoding="latin-1")
    except OSError:
        return refs
    with lines as f:
        for line in f:
            line = line.split("#")[0]
            if "=" not in line:
                continue
            key, val = line.split("=", 1)
            key = key.strip().lower()
            val = val.strip().strip('"')
            if key in ("numbers", "mask", "overlay", "shirt.num-pal") or key.startswith("shorts.num-pal"):
                refs.append(val)
    return refs


def copy_tree(src, dst, dry):
    if dry:
        return 0
    n = 0
    for root, _dirs, files in os.walk(src):
        rel = os.path.relpath(root, src)
        out = os.path.join(dst, rel) if rel != "." else dst
        os.makedirs(out, exist_ok=True)
        for name in files:
            if not name.lower().endswith((".png", ".bmp", ".txt")):
                continue
            shutil.copy2(os.path.join(root, name), os.path.join(out, name))
            n += 1
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("gdb", help="the patch's GDB folder (the one with uni/)")
    ap.add_argument("mod", help="the mod folder, e.g. mods/pech2026")
    ap.add_argument("--teams", help="only these team ids (comma separated)")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()

    uni = os.path.join(a.gdb, "uni")
    if not os.path.isdir(uni):
        sys.exit("no uni/ in %s" % a.gdb)
    mp = os.path.join(uni, "map.txt")
    if not os.path.isfile(mp):
        sys.exit("no uni/map.txt in %s" % a.gdb)
    want = {int(t) for t in a.teams.split(",")} if a.teams else None
    teams = [(i, f) for i, f in read_map(mp) if want is None or i in want]
    if not teams:
        sys.exit("the map has no team%s" % (" of --teams" if want else "s"))

    dst = os.path.join(a.mod, "uni")
    nfiles = nteams = 0
    lines = []
    for tid, folder in teams:
        src = os.path.join(uni, folder)
        if not os.path.isdir(src):
            print("team %d: %s is not in the GDB, left out" % (tid, folder))
            continue
        nfiles += copy_tree(src, os.path.join(dst, folder), a.dry_run)
        nteams += 1
        lines.append('%d,"%s"\n' % (tid, folder))
        # the numbers/palette images a config names can be outside the kit folder
        for slot in SLOTS:
            kdir = os.path.join(src, slot)
            for ref in config_refs(os.path.join(kdir, "config.txt")):
                rel = ref.replace("\\", "/")
                target = os.path.normpath(os.path.join(kdir, rel))
                if not os.path.isfile(target):
                    continue
                inside = os.path.normpath(src)
                if not os.path.abspath(target).startswith(os.path.abspath(inside) + os.sep):
                    continue                       # outside the team folder: not copied
                if not a.dry_run:
                    out = os.path.join(dst, folder, os.path.relpath(target, src))
                    if os.path.abspath(out) != os.path.abspath(os.path.join(dst, folder, slot, os.path.basename(target))):
                        os.makedirs(os.path.dirname(out), exist_ok=True)
                        if not os.path.exists(out):
                            shutil.copy2(target, out)
                            nfiles += 1
    if not a.dry_run:
        os.makedirs(dst, exist_ok=True)
        with open(os.path.join(dst, "map.txt"), "w", encoding="latin-1") as f:
            f.writelines(lines)
    print("%d team(s), %d file(s) -> %s%s" % (nteams, nfiles, dst, " (dry run)" if a.dry_run else ""))


if __name__ == "__main__":
    main()
