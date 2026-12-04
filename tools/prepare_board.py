#!/usr/bin/env python3
"""Prepare the GR-SAKURA SDK from the user's official v223a project archive."""
import argparse
import hashlib
import os
from pathlib import Path, PurePosixPath
import subprocess
import tempfile
import zipfile


ROOT = Path(__file__).resolve().parents[1]
DEST = ROOT / "arduino"
ADAPTER = ROOT / "tools/adapt_board.sh"
ZIP_SHA256 = "6200adb37d955c4586c488ccc681e895de466c94a8c577c96b8baccc2743420b"
PROJECT = "sakura_sketch/"
# These directories in the pinned archive contain only the required modules.
WHOLE_DIRS = {"core", "core/avr", "rx63n", "lib/SPI", "lib/EEPROM/utility"}
# The upstream Ethernet example also contains a second DHCP client, UDP stack
# and timer configuration. Only these files belong to this project's build.
ETHERNET = "lib/Ethernet/utility/"
ETHERNET_FILES = {
    ETHERNET + "driver/" + name
    for name in ("phy.c", "phy.h", "r_ether.c", "r_ether.h", "r_ether_local.h")
} | {
    ETHERNET + "T4_src/" + name
    for name in (
        "checksum/rx/cksum_rx_little.S", "ether.c", "ether.h", "ip.c", "ip.h",
        "r_dhcp_client.h", "r_mw_version.h", "r_stdint.h", "r_t4_itcpip.h",
        "t4define.h", "tcp.c", "tcp.h", "tcp_api.c", "type.h", "udp.h",
    )
}


def install(package, stage):
    for member in package.infolist():
        if member.is_dir() or not member.filename.startswith(PROJECT + "arduino/"):
            continue
        rel = PurePosixPath(member.filename[len(PROJECT + "arduino/"):])
        if str(rel.parent) not in WHOLE_DIRS and str(rel) not in ETHERNET_FILES:
            continue
        target = stage / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(package.read(member).replace(b"\r\n", b"\n"))

    linker = package.read(PROJECT + "linker_script_bin.ld")
    (stage / "linker_script_bin.ld").write_bytes(linker.replace(b"\r\n", b"\n"))
    subprocess.run(["/bin/sh", str(ADAPTER)], cwd=stage, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path,
                        help="sakura-sketch-v223a-e2v7.zip from Renesas")
    archive = parser.parse_args().archive
    # Invalidate the cached SDK when the selected files or local edits change.
    recipe = hashlib.sha256(Path(__file__).read_bytes() + ADAPTER.read_bytes()).hexdigest()
    marker = DEST / ".sakura-sdk"
    ready = marker.is_file() and marker.read_text() == recipe
    if archive is None:
        if ready:
            return
        raise SystemExit("SDK setup required. Run: python3 tools/prepare_board.py /path/to/sakura-sketch-v223a-e2v7.zip")
    with archive.open("rb") as source:
        if hashlib.sha256(source.read()).hexdigest() != ZIP_SHA256:
            raise SystemExit("SDK checksum mismatch. Use the Renesas GR-SAKURA Sketch v223a project ZIP.")
        if ready:
            return
        if DEST.exists():
            raise SystemExit("An existing arduino/ directory is present. Move it aside before preparing the SDK.")
        with tempfile.TemporaryDirectory(prefix=".sakura-sdk-", dir=ROOT) as temp:
            stage = Path(temp) / "arduino"
            stage.mkdir()
            with zipfile.ZipFile(source) as package:
                install(package, stage)
            (stage / marker.name).write_text(recipe)
            try:
                os.rename(stage, DEST)
            except OSError:
                if not marker.is_file() or marker.read_text() != recipe:
                    raise
    print("GR-SAKURA Sketch v223a SDK ready.")


if __name__ == "__main__":
    main()
