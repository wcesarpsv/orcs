import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys


def prepare_package(tmp_path):
    source = Path(__file__).resolve().parents[1] / "flash_c6l.py"
    shutil.copyfile(source, tmp_path / source.name)
    image = tmp_path / "C6L_Meshtastic_Jackpot_v022.bin"
    image.write_bytes(b"test image for checksum verification only")
    (tmp_path / "manifest.json").write_text(json.dumps({"files": {
        image.name: hashlib.sha256(image.read_bytes()).hexdigest()}}))
    return image


def verify(tmp_path):
    return subprocess.run([sys.executable, str(tmp_path / "flash_c6l.py"),
                           "--port", "NONEXISTENT_TEST_PORT", "--verify-only"], capture_output=True, text=True)


def test_verify_only_requires_no_device(tmp_path):
    prepare_package(tmp_path)
    result = verify(tmp_path)
    assert result.returncode == 0
    assert "No device accessed" in result.stdout


def test_corrupt_image_is_rejected(tmp_path):
    image = prepare_package(tmp_path)
    image.write_bytes(b"corrupt")
    result = verify(tmp_path)
    assert result.returncode == 1
    assert "checksum mismatch" in result.stderr

