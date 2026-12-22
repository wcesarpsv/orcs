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
from mesh_clock import MeshClock, authenticated_peer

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


def send_to_panel(args, interface, clock):
    clock.changed.clear()
    jackpot = fetch_api()
    received = threading.Event()
    sequence = time.time_ns()
    queued = {"id": None}
    errors = []

    def on_receive(packet, interface):
        if interface is not clock.interface or not authenticated_peer(packet, clock.peer_key):
            return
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
        if not send_once(interface, jackpot, sequence, 45, on_queued=on_queued):
            LOG.warning("Delivery ACK not confirmed; still waiting for the C6L application report.")
        if not received.wait(max(0, deadline - time.monotonic())):
            LOG.error("No C6L RADIO_TX_OK report for id=%s. Delivery remains unconfirmed; the next cycle can retry without a clock ACK.", queued["id"])
            return False
        if errors:
            LOG.error("C6L REJECTED JACKPOT: %s", errors[-1])
            if errors[-1]["code"] in ("CLOCK_UNSET", "CLOCK_BEHIND"):
                clock.request_sync()
                LOG.info("Clock synchronization requested in background; future jackpot sends remain enabled.")
            return False
        LOG.info("C6L BRIDGE CONFIRMED: three Carmanah frames transmitted successfully for %s/%s/%s.", *jackpot.values)
        LOG.info("Check the panel display to confirm that it applied the three values.")
        return True
    finally:
        pub.unsubscribe(on_receive, "meshtastic.receive.text")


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
            interface = None
            clock = None
            try:
                interface = connect(args)
                require_node(interface, TH01)
                clock = MeshClock(interface)
                pub.subscribe(clock.on_receive, "meshtastic.receive.text")
                clock.request_sync()
                LOG.info("ORCS sender v0.2.4: jackpot sends do not wait for a clock ACK; interval=240s.")
                while True:
                    started = time.monotonic()
                    try:
                        ok = send_to_panel(args, interface, clock)
                    except Exception as error:
                        LOG.error("%s", error)
                        ok = False
                    if not args.loop:
                        return 0 if ok else 1
                    deadline = started + 240
                    while time.monotonic() < deadline:
                        if not interface.isConnected.is_set():
                            raise ConnectionError("TH01 disconnected; reconnecting")
                        if clock.changed.wait(min(1, max(0, deadline - time.monotonic()))):
                            break
            except Exception as error:
                LOG.error("%s", error)
                if not args.loop:
                    return 1
            finally:
                if clock:
                    pub.unsubscribe(clock.on_receive, "meshtastic.receive.text")
                    clock.close()
                if interface:
                    interface.close()
            time.sleep(15)
    except KeyboardInterrupt:
        LOG.info("Stopped")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())

