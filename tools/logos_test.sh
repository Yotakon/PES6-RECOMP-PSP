#!/bin/bash
# Test for editable logos (docs/80): real PSP banks from the ISO, PNG mod overlays, the
# assets/logos.p6pak P6PAK container (from-iso/unpack/pack, CRC rejection) and the patch
# importer validation. Needs data/pes6.iso (or ISO=<path>). Writes only build/logotest/.
#
#   tools/logos_test.sh
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ISO="${ISO:-$ROOT/data/pes6.iso}"
T="$ROOT/build/logotest"
[ -f "$ISO" ] || { echo "missing ISO: $ISO" >&2; exit 1; }
rm -rf "$T"
mkdir -p "$T/mods/prueba/logos" "$T/mods/nada" "$T/out" "$T/out_c" "$T/out_bad" "$T/root/assets" "$T/root_bad/assets"

python3 - "$ROOT" "$ISO" "$T" <<'PY'
import os, struct, sys
root, iso, t = sys.argv[1:]
sys.path.insert(0, os.path.join(root, "tools"))
import pech_crests, pes6_flg
from PIL import Image, ImageDraw

afs, _ = pech_crests.iso_file(iso, "PSP_GAME/USRDIR/0_text.afs")
f = open(iso, "rb")
for slot in (2347, 2350):
    f.seek(afs + slot * 0x8000)
    size = struct.unpack_from("<I", f.read(8), 4)[0] + pes6_flg.BASE
    f.seek(afs + slot * 0x8000)
    open(os.path.join(t, f"bank{slot}.flg"), "wb").write(f.read(size))
f.close()

logos = os.path.join(t, "mods", "prueba", "logos")

def solid(name, w, h, rgb, inset=None):
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    if inset is None:
        d.rectangle((0, 0, w - 1, h - 1), fill=rgb + (255,))
    else:
        d.ellipse((inset, inset, w - 1 - inset, h - 1 - inset), fill=rgb + (255,))
    im.save(os.path.join(logos, name))

solid("0.png", 64, 64, (255, 0, 170), inset=8)       # flag 0: magenta circle
solid("115.png", 64, 64, (0, 220, 255))              # crest 115: cyan full square
solid("120.png", 128, 128, (0, 190, 60), inset=16)   # crest 120: green circle, resized
solid("283.png", 32, 32, (230, 210, 0))              # crest 283: only in the 32 bank
PY

# The reverse helper: export editable PNGs from the ISO's own banks.
python3 "$ROOT/tools/logos_extract.py" "$ISO" "$T/mods/extract" --ids 0,115,120,283 > "$T/extract.log"
python3 - "$T" <<'PY'
import json, os, sys
from PIL import Image
t = sys.argv[1]
d = os.path.join(t, "mods", "extract")
for name, size in (("0.png", (64, 64)), ("115.png", (64, 64)), ("120.png", (64, 64)), ("283.png", (32, 32))):
    assert Image.open(os.path.join(d, "logos", name)).size == size, name
assert json.load(open(os.path.join(d, "mod.json")))["replaces"] == ["logos"]
PY

clang -O1 -Wall -Wextra -Werror -I"$ROOT/runtime/common" -I"$ROOT/third_party/psprecomp/include" \
    "$ROOT/tools/logos_host.c" "$ROOT/runtime/common/logos.c" "$ROOT/runtime/common/png.c" \
    -lz -o "$T/logos_host"

# 1) mod PNG overrides, no container
"$T/logos_host" "$T" "$T/mods" prueba "$T/out" "$T/root" | tee "$T/host.log"
grep -q "banks applied: 2" "$T/host.log"

# 2) container from the ISO: exact banks, then repack with the same PNG overrides
python3 "$ROOT/tools/logos_pack.py" from-iso "$ISO" "$T/root/assets/logos.p6pak" > "$T/fromiso.log"
"$T/logos_host" "$T" "$T/mods" nada "$T/out_c" "$T/root" | tee "$T/host_c.log"
grep -q "banks applied: 2" "$T/host_c.log"
cmp "$T/bank2347.flg" "$T/out_c/out2347.flg"
cmp "$T/bank2350.flg" "$T/out_c/out2350.flg"
python3 "$ROOT/tools/logos_pack.py" unpack "$T/root/assets/logos.p6pak" "$T/unpacked" --ids 0,115,120,283,284 > "$T/unpack.log"
python3 "$ROOT/tools/logos_pack.py" pack "$T/mods/prueba/logos" "$T/root/assets/logos.p6pak" --base "$ISO" > "$T/pack.log"
python3 "$ROOT/tools/logos_pack.py" info "$T/root/assets/logos.p6pak" > "$T/info.log"
grep -q "CREST 2347" "$T/info.log"
grep -q "CREST 2350" "$T/info.log"
"$T/logos_host" "$T" "$T/mods" nada "$T/out_c" "$T/root" | tee "$T/host_c2.log"
grep -q "banks applied: 2" "$T/host_c2.log"
python3 - "$T" <<'PY'
import sys, struct
t = sys.argv[1]
# bad CRC must be refused by the runtime container reader
d = bytearray(open(f"{t}/root/assets/logos.p6pak", "rb").read())
# flip a payload byte of the last entry (after the 16+2*32 byte index)
d[-1] ^= 0xFF
open(f"{t}/root_bad/assets/logos.p6pak", "wb").write(d)
PY
set +e
"$T/logos_host" "$T" "$T/mods" nada "$T/out_bad" "$T/root_bad" > "$T/bad.log" 2>&1
rc=$?
set -e
[ "$rc" -ne 0 ] || exit 1
grep -qi "bad CRC" "$T/bad.log"

# 3) importer validation for logos/ (mod.json zip, raw zip, bad files)
clang -O1 -Wall -Wextra -Werror -I"$ROOT/runtime/common" \
    "$ROOT/runtime/desktop/patch_tool.c" "$ROOT/runtime/common/patch.c" \
    "$ROOT/runtime/common/pcof.c" "$ROOT/runtime/common/lang.c" -lz -lm -o "$T/pes6patch"
python3 - "$T" <<'PY'
import json, os, sys, zipfile
t = sys.argv[1]
png = open(os.path.join(t, "mods", "prueba", "logos", "115.png"), "rb").read()
meta = {"format": 1, "id": "logos-ok", "name": "Mis logos", "base": "ULES00476", "replaces": ["logos"]}
with zipfile.ZipFile(os.path.join(t, "ok_logos.zip"), "w") as z:
    z.writestr("mod.json", json.dumps(meta))
    z.writestr("logos/115.png", png)
with zipfile.ZipFile(os.path.join(t, "raw_logos.zip"), "w") as z:
    z.writestr("Parche/logos/0.png", png)
    z.writestr("Parche/logos/283.png", png)
with zipfile.ZipFile(os.path.join(t, "bad_logos.zip"), "w") as z:
    z.writestr("mod.json", json.dumps(meta))
    z.writestr("logos/115.bmp", png)
with zipfile.ZipFile(os.path.join(t, "bad_id.zip"), "w") as z:
    z.writestr("mod.json", json.dumps(meta))
    z.writestr("logos/999.png", png)
PY
mkdir -p "$T/pm" "$T/audio"
for z in ok_logos raw_logos; do
    out=$(LANG=es_CL.UTF-8 "$T/pes6patch" import "$T/pm" "$ISO" "$T/$z.zip" "$T/audio" - 2>/dev/null || true)
    echo "$out"
    [[ "$out" == ACCEPTED* ]] || exit 1
done
for z in bad_logos bad_id; do
    out=$(LANG=es_CL.UTF-8 "$T/pes6patch" import "$T/pm" "$ISO" "$T/$z.zip" "$T/audio" - 2>/dev/null || true)
    echo "$out"
    [[ "$out" == REFUSED* ]] || exit 1
done

python3 - "$ROOT" "$T" <<'PY'
import os, sys, zlib
root, t = sys.argv[1:]
sys.path.insert(0, os.path.join(root, "tools"))
import pes6_flg
from PIL import Image

def load_bank(path):
    d = open(path, "rb").read()
    b = pes6_flg.Bank(d)
    assert b.build() == d[:len(b.build())], f"{path}: rebuild differs"
    for g in (0, 1, 2):
        for eid, z in b.groups[g]["ents"]:
            assert len(zlib.decompress(z)) == b.w * b.h
    return b

def image(bank, gi, eid):
    ents = {e[0]: e[1] for e in bank.groups[gi]["ents"]}
    px = pes6_flg.to_rgba(bank, gi, zlib.decompress(ents[eid]))
    im = Image.new("RGBA", (bank.w, bank.h))
    im.putdata(px)
    return im

def rgb_close(c1, c2, tol=24):
    return all(abs(a - b) <= tol for a, b in zip(c1[:3], c2[:3]))

def check_override(bank, gi, eid, rgb, transparent_corner=True):
    im = image(bank, gi, eid)
    w, h = im.size
    mid = im.getpixel((w // 2, h // 2))
    assert mid[3] >= 128 and rgb_close(mid, rgb), f"bank {bank.w} g{gi} id{eid}: centre {mid} != {rgb}"
    if transparent_corner:
        c = im.getpixel((0, 0))
        assert c[3] == 0, f"bank {bank.w} g{gi} id{eid}: corner not transparent: {c}"

def max_diff(a, b):
    aa, bb = a.tobytes(), b.tobytes()
    worst = 0
    for i in range(0, len(aa), 4):
        if aa[i + 3] < 128 or bb[i + 3] < 128:
            continue
        for k in range(3):
            worst = max(worst, abs(aa[i + k] - bb[i + k]))
    return worst

b32_old = load_bank(os.path.join(t, "bank2347.flg"))
b64_old = load_bank(os.path.join(t, "bank2350.flg"))
for label, outdir in (("mod PNG", "out"), ("P6PAK", "out_c")):
    b32 = load_bank(os.path.join(t, outdir, "out2347.flg"))
    b64 = load_bank(os.path.join(t, outdir, "out2350.flg"))
    assert (b32.w, b64.w) == (32, 64)
    check_override(b64, 0, 0, (255, 0, 170))
    check_override(b64, 1, 0, (0, 220, 255), transparent_corner=False)
    check_override(b64, 1, 5, (0, 190, 60), transparent_corner=False)
    check_override(b32, 0, 0, (255, 0, 170))
    check_override(b32, 1, 0, (0, 220, 255), transparent_corner=False)
    check_override(b32, 1, 5, (0, 190, 60), transparent_corner=False)
    check_override(b32, 1, 168, (230, 210, 0), transparent_corner=False)
    assert 168 not in {e[0] for e in b64.groups[1]["ents"]}
    d = max_diff(image(b64_old, 1, 1), image(b64, 1, 1))
    assert d <= 40, f"{label}: untouched crest 116 drifted too much: max diff {d}"
    d = max_diff(image(b32_old, 1, 1), image(b32, 1, 1))
    assert d <= 40, f"{label}: untouched 32x32 crest 116 drifted too much: max diff {d}"
print(f"logos OK: PNG mods and P6PAK banks valid, overrides exact, untouched max diff {d}")
PY
echo "PASS"
