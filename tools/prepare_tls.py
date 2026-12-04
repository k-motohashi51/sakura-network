#!/usr/bin/env python3
"""Install the pinned embedded TLS sources for both e2 studio and headless builds."""
import hashlib
import os
from pathlib import Path
import shutil
import sys
import tarfile
import tempfile
import urllib.request

VERSION = "3.6.8"
SHA256 = "bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b"
PACKAGE = "mbedtls-" + VERSION
ROOT = Path(__file__).resolve().parents[1]
DEST = ROOT / "vendor" / PACKAGE
URL = f"https://github.com/Mbed-TLS/mbedtls/releases/download/{PACKAGE}/{PACKAGE}.tar.bz2"

def main():
    if (DEST / ".ready").is_file():
        return
    DEST.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=DEST.parent) as temp:
        temp = Path(temp)
        archive = temp / "release.tar.bz2"
        if len(sys.argv) == 2:
            shutil.copyfile(sys.argv[1], archive)
        else:
            print(f"Downloading {PACKAGE}...", flush=True)
            with urllib.request.urlopen(URL, timeout=60) as response, archive.open("wb") as target:
                shutil.copyfileobj(response, target)
        if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
            raise SystemExit("Mbed TLS release checksum mismatch")
        stage = temp / PACKAGE
        with tarfile.open(archive, "r:bz2") as release:
            for item in release:
                path = Path(item.name)
                if not item.isfile() or path.parts[0] != PACKAGE or ".." in path.parts:
                    continue
                rel = path.relative_to(PACKAGE)
                if rel.parts[0] not in ("include", "library", "LICENSE"):
                    continue
                if rel.parts[0] == "library" and rel.suffix not in (".c", ".h"):
                    continue
                out = stage / rel
                out.parent.mkdir(parents=True, exist_ok=True)
                with release.extractfile(item) as source, out.open("wb") as target:
                    shutil.copyfileobj(source, target)
        (stage / "include/mbedtls/mbedtls_config.h").write_text('#include "src/tls_config.h"\n')
        (stage / ".ready").write_text(SHA256 + "\n")
        try:
            os.rename(stage, DEST)
        except OSError:
            if not (DEST / ".ready").is_file():
                raise

if __name__ == "__main__":
    main()
