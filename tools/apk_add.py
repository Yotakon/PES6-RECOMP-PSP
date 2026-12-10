#!/usr/bin/env python3
"""Add files or directories to an APK without the `zip` tool (Termux has none).

    tools/apk_add.py <apk> <path-in-apk> <file-or-dir> [--stored]

<path-in-apk> is the name inside the APK; a directory is added with its own name as
prefix (as `cd dir && zip -r apk name` would). --stored keeps the entries uncompressed,
which the host needs for the bundled ISO (AAsset_openFileDescriptor64 reads it in place).

The APK is updated in place; entries already present are replaced. No alignment is done:
the manifest uses extractNativeLibs="true", so the libraries are extracted by the
package manager before loading and do not need to be 4-byte aligned in the zip.
"""
import os
import sys
import zipfile

STORED_EXT = (".iso", ".cso")   # always stored: the host maps them from the APK


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    stored = "--stored" in argv
    if len(args) != 3:
        print(__doc__.strip())
        return 2
    apk, inner, src = args
    inner = inner.rstrip("/")
    names = []
    if os.path.isdir(src):
        for root, _dirs, files in os.walk(src):
            for f in files:
                p = os.path.join(root, f)
                names.append((os.path.join(inner, os.path.relpath(p, src)), p))
    else:
        names.append((inner, src))
    with zipfile.ZipFile(apk, "a", zipfile.ZIP_DEFLATED) as z:
        for arc, path in sorted(names):
            st = os.stat(path)
            zi = zipfile.ZipInfo(arc, (1980, 1, 1, 0, 0, 0))
            zi.external_attr = 0o644 << 16
            keep = stored or arc.lower().endswith(STORED_EXT)
            zi.compress_type = zipfile.ZIP_STORED if keep else zipfile.ZIP_DEFLATED
            with open(path, "rb") as f, z.open(zi, "w") as out:
                while True:
                    b = f.read(1 << 20)
                    if not b:
                        break
                    out.write(b)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
