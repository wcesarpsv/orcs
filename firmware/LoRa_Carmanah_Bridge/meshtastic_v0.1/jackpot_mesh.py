"""ORCS API to an addressed Meshtastic text packet, using existing firmware."""
import argparse
import json
import logging
import re
import threading
import time
import urllib.request
from dataclasses import dataclass

API_URL = "https://orcs-reports.vercel.app/api/jackpots"
TH01 = "!92560428"
TM01 = "!f115b064"
LOG = logging.getLogger("jackpot")


@dataclass(frozen=True)
class Jackpot:
    one: int
    two: int
    three: int
    generated: int
    expires: int

    @property
    def values(self):
        return self.one, self.two, self.three

    def text(self, sequence):
        return (f"JP1;RJone={self.one};RJtwo={self.two};RJthree={self.three};"
                f"GEN={self.generated};EXP={self.expires};SEQ={sequence}")


def parse_api(data, now):
    if not isinstance(data, dict) or data.get("schema_version") != 1:
        raise ValueError("Unsupported API schema")
    if data.get("status") != "ok" or data.get("transmit_allowed") is not True:
        raise ValueError("API blocked transmission")
    fields = data.get("values")
    if not isinstance(fields, dict):
        raise ValueError("Missing jackpot values")
    values = [fields.get(k) for k in ("lotto_max", "gold_ball", "maxmillions")]
    for index, value in enumerate(values):
        if type(value) is not int or not (0 if index == 2 else 1) <= value <= 200:
            raise ValueError("Jackpot outside the validated Carmanah range")
    generated, expires = data.get("generated_at_unix"), data.get("expires_at_unix")
    if type(generated) is not int or type(expires) is not int:
        raise ValueError("Missing API timestamps")
    if not generated <= now + 30 or not generated < expires or not now < expires:
        raise ValueError("API data expired or clock incorrect")
    if now - generated > 300 or expires - generated > 300:
        raise ValueError("API validity exceeds five minutes")
    return Jackpot(*values, generated, expires)


def fetch_api():
    request = urllib.request.Request(API_URL, headers={"User-Agent": "ORCS-Jackpot-Mesh/0.1"})
    with urllib.request.urlopen(request, timeout=20) as response:
        raw = response.read(65537)
    if len(raw) > 65536:
        raise ValueError("API response too large")
    return parse_api(json.loads(raw), time.time())


FRAME = re.compile(r"JP1;RJone=(\d+);RJtwo=(\d+);RJthree=(\d+);GEN=(\d+);EXP=(\d+);SEQ=(\d+)")


def parse_frame(text, now):
    match = FRAME.fullmatch(text)
    if not match:
        raise ValueError("Invalid jackpot frame")
    one, two, three, generated, expires, sequence = map(int, match.groups())
    jackpot = parse_api({"schema_version": 1, "status": "ok", "transmit_allowed": True,
                         "generated_at_unix": generated, "expires_at_unix": expires,
                         "values": {"lotto_max": one, "gold_ball": two, "maxmillions": three}}, now)
    if sequence < 1:
        raise ValueError("Invalid sequence")
    return jackpot, sequence


def connect(args):
    if args.host:
        from meshtastic.tcp_interface import TCPInterface
        return TCPInterface(args.host, timeout=30)
    from meshtastic.serial_interface import SerialInterface
    return SerialInterface(devPath=args.port, timeout=30)


def require_node(interface, expected):
    actual = f"!{interface.myInfo.my_node_num:08x}"
    if actual != expected:
        raise ValueError(f"Connected to {actual}, expected {expected}. Check the IP/port.")


def send_once(interface, jackpot, sequence, timeout, on_queued=None):
    if time.time() >= jackpot.expires:
        raise ValueError("Jackpot expired before sending")
    peer = interface.nodes.get(TM01, {})
    if not peer.get("user", {}).get("publicKey"):
        raise ValueError("TH01 has not learned TM01's public key. Exchange a direct message in the app first.")
    done = threading.Event()
    result = {}

    def onAckNak(packet):
        result.update(packet)
        done.set()

    packet = interface.sendText(jackpot.text(sequence), destinationId=TM01,
                                wantAck=True, onResponse=onAckNak, hopLimit=3)
    if on_queued:
        on_queued(packet.id)
    LOG.info("QUEUED id=%s -> TM01: %s", packet.id, jackpot.text(sequence))
    if not done.wait(timeout):
        LOG.warning("No delivery confirmation within %ss. It may arrive later.", timeout)
        return False
    reason = result.get("decoded", {}).get("routing", {}).get("errorReason", "NONE")
    if reason != "NONE":
        LOG.warning("Delivery failed: %s", reason)
        return False
    # A local/implicit acknowledgement is insufficient evidence of destination delivery.
    if result.get("from") != int(TM01[1:], 16):
        LOG.warning("Acknowledgement from another node. TM01 delivery remains unconfirmed.")
        return False
    LOG.info("ACK FROM TM01: received by the C6L radio. This ACK does not confirm Carmanah output.")
    return True


def listen(args):
    from pubsub import pub
    interface = connect(args)
    require_node(interface, TM01)
    last = [0]

    def on_receive(packet, interface):
        if packet.get("from") != int(TH01[1:], 16) or packet.get("to") != int(TM01[1:], 16):
            return
        text = packet.get("decoded", {}).get("text", "")
        if not text.startswith("JP1;"):
            return
        try:
            jackpot, seq = parse_frame(text, time.time())
            if seq <= last[0]:
                raise ValueError("Duplicate or older sequence")
            last[0] = seq
            LOG.info("RECEIVED ON TM01: Lotto Max=%s Gold Ball=%s Maxmillions=%s SEQ=%s",
                     *jackpot.values, seq)
        except ValueError as error:
            LOG.warning("Rejected jackpot: %s", error)

    pub.subscribe(on_receive, "meshtastic.receive.text")
    try:
        LOG.info("Listening on TM01. This diagnostic does not transmit to the Carmanah.")
        while True:
            time.sleep(1)
    finally:
        pub.unsubscribe(on_receive, "meshtastic.receive.text")
        interface.close()


def run(args):
    if args.check_api:
        jackpot = fetch_api()
        print(jackpot.text(time.time_ns()))
        print("API valid. No connection to a radio and no RF transmission.")
        return 0
    if args.listen:
        listen(args)
        return 0
    previous = None
    last_sent = None
    while True:
        started = time.monotonic()
        interface = None
        try:
            jackpot = fetch_api()
            due = last_sent is None or started - last_sent >= 240
            if jackpot.values != previous or due:
                interface = connect(args)
                require_node(interface, TH01)
                last_sent = time.monotonic()
                confirmed = send_once(interface, jackpot, time.time_ns(), args.ack_timeout)
                previous = jackpot.values
                if args.once:
                    return 0 if confirmed else 2
            else:
                LOG.info("API valid; values unchanged. Next heartbeat at four minutes.")
        except Exception as error:
            LOG.error("No new transmission: %s", error)
            if args.once:
                return 1
        finally:
            if interface:
                interface.close()
        # Re-fetch every two minutes, without replaying cached API data after a failure.
        time.sleep(max(0, 120 - (time.monotonic() - started)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    transport = parser.add_mutually_exclusive_group()
    transport.add_argument("--host", help="TH01 Wi-Fi IP, or TM01 IP with --listen")
    transport.add_argument("--port", help="Serial port, e.g. COM34 or COM36")
    parser.add_argument("--check-api", action="store_true", help="Validate API without RF transmission")
    parser.add_argument("--listen", action="store_true", help="Read jackpot frames on TM01")
    parser.add_argument("--once", action="store_true", help="Send one fresh snapshot and wait for ACK")
    parser.add_argument("--ack-timeout", type=int, default=90)
    args = parser.parse_args()
    if not args.check_api and not (args.host or args.port):
        parser.error("Provide --host or --port")
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    try:
        return run(args)
    except KeyboardInterrupt:
        LOG.info("Stopped")
        return 0
    except Exception as error:
        LOG.error("%s", error)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
