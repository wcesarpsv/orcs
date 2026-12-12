"""Send fresh jackpots and wait for the C6L's IEEE 802.15.4 transmit report."""
import argparse
import logging
import pathlib
import re
import sys
import threading
import time

sys.path.append(str(pathlib.Path(__file__).resolve().parent.parent / "meshtastic_v0.1"))
from jackpot_mesh import LOG, TH01, TM01, connect, fetch_api, require_node, send_once
from pubsub import pub

REPORT = re.compile(r"JP1ACK;SEQ=(\d+);STATE=RADIO_TX_OK;RJone=(\d+);RJtwo=(\d+);RJthree=(\d+)")
ERROR_REPORT = re.compile(r"JP1ERR;ID=(\d+);CODE=([A-Z_]+);NOW=(\d+);GEN=(\d+);EXP=(\d+);LEN=(\d+);TAIL=([0-9A-F]*)")


def matches_report(packet, sequence, values):
    if packet.get("from") != int(TM01[1:], 16) or packet.get("to") != int(TH01[1:], 16):
        return False
    if not packet.get("pkiEncrypted", False):
        return False
    match = REPORT.fullmatch(packet.get("decoded", {}).get("text", ""))
    return bool(match and tuple(map(int, match.groups())) == (sequence, *values))


def matching_error(packet, request_id):
    if packet.get("from") != int(TM01[1:], 16) or packet.get("to") != int(TH01[1:], 16):
        return None
    if not packet.get("pkiEncrypted", False):
        return None
    match = ERROR_REPORT.fullmatch(packet.get("decoded", {}).get("text", ""))
    if not match or int(match[1]) != request_id:
        return None
    return {"code": match[2], "now": int(match[3]), "generated": int(match[4]),
            "expires": int(match[5]), "length": int(match[6]), "tail": match[7]}


def send_to_panel(args):
    jackpot = fetch_api()
    interface = connect(args)
    received = threading.Event()
    sequence = time.time_ns()
    queued = {"id": None}
    errors = []

    def on_receive(packet, interface):
        if matches_report(packet, sequence, jackpot.values):
            received.set()
        error = matching_error(packet, queued["id"])
        if error:
            errors.append(error)
            received.set()

    def on_queued(request_id):
        queued["id"] = request_id

    pub.subscribe(on_receive, "meshtastic.receive.text")
    try:
        require_node(interface, TH01)
        deadline = time.monotonic() + 120
        send_once(interface, jackpot, sequence, 45, on_queued=on_queued)
        if not received.wait(max(0, deadline - time.monotonic())):
            LOG.error("No C6L RADIO_TX_OK report. Check its clock, bridge screen and USB logs. Radio ACK alone is insufficient.")
            return False
        if errors:
            LOG.error("C6L REJECTED JACKPOT: %s", errors[-1])
            return False
        LOG.info("C6L BRIDGE CONFIRMED: three Carmanah frames transmitted successfully for %s/%s/%s.", *jackpot.values)
        LOG.info("Check the panel display to confirm that it applied the three values.")
        return True
    finally:
        pub.unsubscribe(on_receive, "meshtastic.receive.text")
        interface.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="192.168.2.81")
    parser.add_argument("--port", help="Use USB instead of Wi-Fi, e.g. COM34")
    parser.add_argument("--loop", action="store_true", help="Fetch and send a fresh snapshot every four minutes")
    args = parser.parse_args()
    if args.port:
        args.host = None
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    try:
        while True:
            started = time.monotonic()
            try:
                ok = send_to_panel(args)
            except Exception as error:
                LOG.error("%s", error)
                ok = False
            if not args.loop:
                return 0 if ok else 1
            time.sleep(max(0, 240 - (time.monotonic() - started)))
    except KeyboardInterrupt:
        LOG.info("Stopped")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
