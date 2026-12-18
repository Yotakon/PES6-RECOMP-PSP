#!/bin/bash
# Test for editable logos (docs/80): real PSP banks from the ISO, deterministic per-logo
# replacement preserving untouched logos and soft alpha, P6PAK container (from-iso/unpack/
# pack/set, CRC rejection), PNG mod overlays and the patch importer validation.
# Needs data/pes6.iso (or ISO=<path>). Writes only build/logotest/.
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

# Soft-alpha fixtures for deterministic set (like PES Logo Maker output).
def soft(path, w, h):
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((4, 4, w - 5, h - 5), fill=(18, 40, 150, 255))
    d.ellipse((w // 4, h // 4, w - 1 - w // 4, h - 1 - h // 4), fill=(250, 250, 246, 255))
    d.ellipse((w // 2 - 2, h // 2 - 2, w // 2 + 2, h // 2 + 2), fill=(255, 205, 0, 127))
    for x in range(2):
        for y in range(2):
            d.point((3 + x, 3 + y), fill=(232, 161, 0, 85))
    im.save(path)

soft(os.path.join(t, "src120_64.png"), 64, 64)
soft(os.path.join(t, "src120_32.png"), 32, 32)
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

# 1) mod PNG overrides, no container (runtime rebuilds with its shared quantiser)
"$T/logos_host" "$T" "$T/mods" prueba "$T/out" "$T/root" | tee "$T/host.log"
grep -q "banks applied: 2" "$T/host.log"

# 2) container: exact from ISO, deterministic set with soft alpha, unpack/pack round-trip
python3 "$ROOT/tools/logos_pack.py" from-iso "$ISO" "$T/root/assets/logos.p6pak" > "$T/fromiso.log"
"$T/logos_host" "$T" "$T/mods" nada "$T/out_c" "$T/root" | tee "$T/host_c.log"
grep -q "banks applied: 2" "$T/host_c.log"
cmp "$T/bank2347.flg" "$T/out_c/out2347.flg"
cmp "$T/bank2350.flg" "$T/out_c/out2350.flg"
python3 "$ROOT/tools/logos_pack.py" set "$T/root/assets/logos.p6pak" 120 \
    "$T/src120_64.png" "$T/src120_32.png" --out "$T/root/assets/logos.p6pak" > "$T/set.log"
cat "$T/set.log"
python3 "$ROOT/tools/logos_pack.py" unpack "$T/root/assets/logos.p6pak" "$T/unpacked" --ids 116,120 > "$T/unpack.log"
python3 - "$T" <<'PY'
import os, sys
from PIL import Image
t = sys.argv[1]
d = os.path.join(t, "unpacked")
for n in ("116.png", "116_32.png", "120.png", "120_32.png"):
    assert os.path.exists(os.path.join(d, n)), n
assert Image.open(os.path.join(d, "120.png")).getpixel((32, 32))[3] == 128
PY
# edit 116 (64x64 only) and pack over the ISO base without touching anything else
mkdir -p "$T/edit116"
python3 - "$T" <<'PY'
import sys
from PIL import Image, ImageDraw
t = sys.argv[1]
im = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
d = ImageDraw.Draw(im)
d.rectangle((12, 12, 51, 51), fill=(240, 20, 20, 200))
im.save(f"{t}/edit116/116.png")
PY
python3 "$ROOT/tools/logos_pack.py" pack "$T/edit116" "$T/edited.p6pak" --base "$ISO" > "$T/pack.log"
cat "$T/pack.log"
python3 "$ROOT/tools/logos_pack.py" unpack "$T/root/assets/logos.p6pak" "$T/allpng" > "$T/unpack_all.log"
python3 "$ROOT/tools/logos_pack.py" pack "$T/allpng" "$T/roundtrip.p6pak" --base "$T/root/assets/logos.p6pak" > "$T/pack_all.log"
python3 "$ROOT/tools/logos_pack.py" info "$T/root/assets/logos.p6pak" > "$T/info.log"
grep -q "CREST 2347" "$T/info.log"
grep -q "CREST 2350" "$T/info.log"
"$T/logos_host" "$T" "$T/mods" nada "$T/out_c" "$T/root" | tee "$T/host_c2.log"
grep -q "banks applied: 2" "$T/host_c2.log"
python3 - "$T" <<'PY'
import sys
t = sys.argv[1]
# bad CRC must be refused by the runtime container reader
d = bytearray(open(f"{t}/root/assets/logos.p6pak", "rb").read())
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
import logos_pack, pes6_flg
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

# 1) mod PNG runtime output
b32 = load_bank(os.path.join(t, "out", "out2347.flg"))
b64 = load_bank(os.path.join(t, "out", "out2350.flg"))
assert (b32.w, b64.w) == (32, 64)
check_override(b64, 0, 0, (255, 0, 170))
check_override(b64, 1, 0, (0, 220, 255), transparent_corner=False)
check_override(b64, 1, 5, (0, 190, 60), transparent_corner=False)
check_override(b32, 0, 0, (255, 0, 170))
check_override(b32, 1, 0, (0, 220, 255), transparent_corner=False)
assert 168 not in {e[0] for e in b64.groups[1]["ents"]}
PY
# 2) deterministic container edit: other logos/palette entries byte-identical, alpha preserved.
python3 - "$ROOT" "$ISO" "$T" <<'PY'
import os, sys, zlib
root, iso, t = sys.argv[1], sys.argv[2], sys.argv[3]
sys.path.insert(0, os.path.join(root, "tools"))
import logos_pack, pes6_flg
from PIL import Image

def map_rgba(bank):
    return logos_pack._bank_images_map(bank)

orig = logos_pack.rd_banks_iso(iso)
after = logos_pack.p6pak_read(os.path.join(t, "root", "assets", "logos.p6pak"))
edit = logos_pack.p6pak_read(os.path.join(t, "edited.p6pak"))
rt = logos_pack.p6pak_read(os.path.join(t, "roundtrip.p6pak"))

for slot in (2347, 2350):
    bo = pes6_flg.Bank(orig[slot]); ba = pes6_flg.Bank(after[slot])
    mo, ma = map_rgba(bo), map_rgba(ba)
    changed = [lid for lid in mo if lid != 120 and mo[lid].convert("RGBA").tobytes() != ma[lid].convert("RGBA").tobytes()]
    assert not changed, (slot, changed)
    if slot == 2347:
        assert ba.groups[0]["pal"] == bo.groups[0]["pal"] and ba.groups[1]["pal"] == bo.groups[1]["pal"]
        assert ma[120].convert("RGBA").tobytes() != mo[120].convert("RGBA").tobytes()
    else:
        for gi in (0, 1):
            for ea, eb in zip(bo.groups[gi]["ents"], ba.groups[gi]["ents"]):
                lid = ea[0] if gi == 0 else 115 + ea[0]
                if lid != 120:
                    assert ea[1] == eb[1], f"stream changed for {lid}"

# soft alpha in the 64 bank kept (gold 255,205,0 alpha 127 -> 128 effective)
gold = None
for p in map_rgba(pes6_flg.Bank(after[2350]))[120].convert("RGBA").getdata():
    if p[0] == 255 and p[1] == 205 and p[2] == 0 and p[3] > 0:
        gold = p
        break
assert gold == (255, 205, 0, 128), gold

# round-trip of unchanged unpacked PNGs preserves the container's banks exactly
for slot in (2347, 2350):
    assert logos_pack.p6pak_read(os.path.join(t, "roundtrip.p6pak"))[slot] == after[slot], slot

# pack edited 116 (64 bank only, soft alpha 200->200 effective)
m_before = map_rgba(pes6_flg.Bank(orig[2350]))
m_edit = map_rgba(pes6_flg.Bank(edit[2350]))
diff = [lid for lid in m_before if m_before[lid].convert("RGBA").tobytes() != m_edit[lid].convert("RGBA").tobytes()]
assert diff == [116], diff
mid = m_edit[116].convert("RGBA").getpixel((32, 32))
assert mid == (240, 20, 20, 200), mid
print("logos OK: deterministic edits keep untouched logos identical, alpha preserved, pack/set valid")
PY
echo "PASS"
