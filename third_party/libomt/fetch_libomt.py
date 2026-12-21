#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Downloads the official Open Media Transport binary release and copies the
libomt files this project needs into third_party/libomt.

    python third_party/libomt/fetch_libomt.py            # Windows x64 + macOS
    python third_party/libomt/fetch_libomt.py --check    # only verify what is there

Standard library only (usable in CI). The release zip is checked against a
pinned SHA-256 before anything is extracted.
"""
import argparse
import hashlib
import io
import pathlib
import sys
import urllib.request
import zipfile

VERSION = "v1.0.0.19"
URL = ("https://github.com/openmediatransport/libomtnet/releases/download/"
       f"{VERSION}/OpenMediaTransport.Binaries.Release.{VERSION}.zip")
ZIP_SHA256 = "c62460174499dabe703e3e57372daf5f1dd95f890355d11e30052b9ed35bdac4"

HERE = pathlib.Path(__file__).resolve().parent
# zip member -> destination (relative to this folder)
FILES = {
    "LICENSE.txt": "LICENSE.txt",
    "Libraries/Winx64/libomt.h": "include/libomt.h",
    "Libraries/Winx64/libomt.dll": "win-x64/libomt.dll",
    "Libraries/Winx64/libomt.lib": "win-x64/libomt.lib",
    "Libraries/MacOS/libomt.dylib": "macos/libomt.dylib",
}
# Expected SHA-256 of the extracted files (release v1.0.0.19).
FILE_SHA256 = {
    "win-x64/libomt.dll": "673b1d33222295f1c9190c54cefc89d5e322301702532e2c8fe78a16e8aa28da",
    "win-x64/libomt.lib": "a0e9d488d4d96323983e9d83f9ca40c06b0d7d84e5d501b80bf19091249ed802",
    "include/libomt.h": "71530e127f05413252c25881ea061e4dee1d8b09dce2d251e4b04a571b303a66",
}


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def check() -> bool:
    ok = True
    for rel, digest in FILE_SHA256.items():
        p = HERE / rel
        if not p.exists():
            print(f"missing  {rel}")
            ok = False
        elif sha256(p.read_bytes()) != digest:
            print(f"MISMATCH {rel}")
            ok = False
        else:
            print(f"ok       {rel}")
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="only verify the files already present")
    ap.add_argument("--no-macos", action="store_true", help="skip libomt.dylib")
    args = ap.parse_args()
    if args.check:
        return 0 if check() else 1

    print(f"Downloading {URL}")
    with urllib.request.urlopen(URL, timeout=300) as r:
        data = r.read()
    if sha256(data) != ZIP_SHA256:
        print("ERROR: release zip SHA-256 does not match the pinned value; aborting.")
        return 1
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        for member, rel in FILES.items():
            if args.no_macos and rel.startswith("macos/"):
                continue
            dest = HERE / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(z.read(member))
            print(f"wrote    {rel}")
    return 0 if check() else 1


if __name__ == "__main__":
    sys.exit(main())
