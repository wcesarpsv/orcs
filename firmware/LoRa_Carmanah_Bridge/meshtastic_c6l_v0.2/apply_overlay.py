"""Apply the ORCS bridge to the matching Meshtastic 2.7.26 source checkout."""
import argparse
import pathlib
import shutil
import subprocess

BASE_COMMIT = "54e0d8d0ab2ff56b3a9ce967e53f79e49af560fb"
ENV = """
[env:m5stack-unitc6l-jackpot]
extends = env:m5stack-unitc6l
build_flags =
  ${env:m5stack-unitc6l.build_flags}
  -D ORCS_JACKPOT_BRIDGE=1
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=pathlib.Path)
    args = parser.parse_args()
    root = args.firmware.resolve()
    actual = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip()
    if actual != BASE_COMMIT:
        parser.error(f"Use Meshtastic commit {BASE_COMMIT}, found {actual}")
    overlay = pathlib.Path(__file__).resolve().parent / "overlay"
    for source in overlay.rglob("*"):
        if source.is_file():
            target = root / source.relative_to(overlay)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
    module_file = root / "src/modules/Modules.cpp"
    text = module_file.read_text()
    if '#include "modules/JackpotBridgeModule.h"' not in text:
        anchor = '#include "modules/RoutingModule.h"'
        if text.count(anchor) != 1:
            parser.error("Module include anchor changed")
        text = text.replace(anchor, '#include "modules/JackpotBridgeModule.h"\n' + anchor)
    if "new JackpotBridgeModule();" not in text:
        anchor = "    routingModule = new RoutingModule();"
        if text.count(anchor) != 1:
            parser.error("Module initialization anchor changed")
        text = text.replace(anchor, "#if defined(ORCS_JACKPOT_BRIDGE) && defined(M5STACK_UNITC6L)\n"
                            "    new JackpotBridgeModule();\n#endif\n" + anchor)
    module_file.write_text(text)
    ini_file = root / "variants/esp32c6/m5stack_unitc6l/platformio.ini"
    text = ini_file.read_text()
    if "[env:m5stack-unitc6l-jackpot]" not in text:
        ini_file.write_text(text + "\n" + ENV)
    print("ORCS bridge overlay applied. Build with pio run -e m5stack-unitc6l-jackpot")


if __name__ == "__main__":
    main()

