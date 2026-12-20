"""Validate the release hash and update only the ESP32-C6 application partition."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--verify-only", action="store_true")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent
    image = root / "C6L_Meshtastic_Jackpot_v023.bin"
    manifest = json.loads((root / "manifest.json").read_text())
    expected = manifest["files"][image.name]
    if hashlib.sha256(image.read_bytes()).hexdigest() != expected:
        raise ValueError("Firmware checksum mismatch. Extract the original ZIP again.")
    if args.verify_only:
        print("Firmware checksum verified. No device accessed.")
        return 0
    print("Updating the C6L application at 0x10000. NVS, keys and settings are retained.")
    command = [sys.executable, "-m", "esptool", "--chip", "esp32c6", "--port", args.port,
               "--baud", "115200", "write-flash", "0x10000", str(image)]
    return subprocess.call(command)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, OSError) as error:
        print(error, file=sys.stderr)
        raise SystemExit(1)

