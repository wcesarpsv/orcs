"""Answer bounded C6L clock challenges over the existing PKI direct-message link."""
import base64
import pathlib
import queue
import re
import sys
import threading
import time

sys.path.append(str(pathlib.Path(__file__).resolve().parent.parent / "meshtastic_v0.1"))
from jackpot_mesh import LOG, TH01, TM01

CHALLENGE = re.compile(r"JPT1;NONCE=([0-9A-F]{32})")
CLOCK_ACK = re.compile(r"JPT1ACK;NONCE=([0-9A-F]{32});UTC=([0-9]{1,10})")


def key_bytes(value):
    if isinstance(value, bytes):
        return value
    if isinstance(value, str):
        try:
            return base64.b64decode(value, validate=True)
        except ValueError:
            return b""
    return b""


def authenticated_peer(packet, key):
    return (packet.get("from") == int(TM01[1:], 16)
            and packet.get("to") == int(TH01[1:], 16)
            and packet.get("pkiEncrypted") is True
            and not packet.get("viaMqtt", False)
            and len(key) == 32 and key_bytes(packet.get("publicKey")) == key)


class MeshClock:
    def __init__(self, interface):
        self.interface = interface
        self.peer_key = key_bytes(interface.nodes.get(TM01, {}).get("user", {}).get("publicKey"))
        if len(self.peer_key) != 32:
            raise ValueError("TH01 needs TM01's public key. Exchange a direct message first.")
        self.queue = queue.Queue(maxsize=16)
        self.ready = threading.Event()
        self.changed = threading.Event()
        self.stopped = threading.Event()
        self.pending = None
        self.answered = {}
        self.last_synced = None
        self.last_sent = 0.0
        self.probe_requested = threading.Event()
        self.probe_enabled = False
        self.next_probe_at = 0.0
        self.worker = threading.Thread(target=self.run, name="mesh-clock", daemon=True)
        self.worker.start()

    def on_receive(self, packet, interface):
        if interface is not self.interface or not authenticated_peer(packet, self.peer_key):
            return
        text = packet.get("decoded", {}).get("text", "")
        if CHALLENGE.fullmatch(text) or CLOCK_ACK.fullmatch(text):
            try:
                self.queue.put_nowait((text, time.monotonic()))
            except queue.Full:
                LOG.warning("Clock queue full; waiting for next C6L retry")

    def handle(self, text, received_at):
        now_mono = time.monotonic()
        if now_mono - received_at >= 10:
            return
        ack = CLOCK_ACK.fullmatch(text)
        if ack:
            if (self.pending and ack[1] == self.pending[0]
                    and now_mono - self.pending[1] < 60
                    and abs(time.time() - int(ack[2])) <= 65):
                self.pending = None
                self.last_synced = now_mono
                self.ready.set()
                self.changed.set()
                self.probe_enabled = False
                LOG.info("C6L CLOCK SYNC CONFIRMED via Meshtastic; UTC=%s", ack[2])
            return
        match = CHALLENGE.fullmatch(text)
        if not match:
            return
        nonce = match[1]
        self.answered = {n: t for n, t in self.answered.items() if now_mono - t < 300}
        if now_mono - self.answered.get(nonce, -1000) < 10 or now_mono - self.last_sent < 3:
            return
        utc = int(time.time())
        if not 1600000000 <= utc <= 0xffffffff - 60:
            raise ValueError("Notebook clock is invalid")
        self.pending = (nonce, now_mono)
        self.interface.sendText(f"JPT1;NONCE={nonce};UTC={utc}", destinationId=TM01,
                                wantAck=False, hopLimit=3)
        self.answered[nonce] = now_mono
        self.last_sent = now_mono
        LOG.info("UTC response queued through TH01; C6L receipt/acceptance is not confirmed yet.")

    def run(self):
        while not self.stopped.is_set():
            try:
                self.probe_if_due()
            except Exception as error:
                LOG.error("Background clock request failed: %s", error)
            try:
                text, received_at = self.queue.get(timeout=0.5)
            except queue.Empty:
                continue
            try:
                self.handle(text, received_at)
            except Exception as error:
                LOG.error("Clock response failed: %s", error)

    def request_sync(self):
        self.probe_requested.set()

    def probe_if_due(self):
        if self.probe_requested.is_set():
            self.probe_requested.clear()
            self.probe_enabled = True
            self.next_probe_at = 0.0
        now = time.monotonic()
        if not self.probe_enabled or now < self.next_probe_at:
            return
        if self.pending and now - self.pending[1] < 60:
            return
        self.next_probe_at = now + 180
        self.interface.sendText("JPT1;GET", destinationId=TM01, wantAck=False, hopLimit=3)
        LOG.info("Background clock request queued; jackpot sending does not wait for its confirmation.")

    def close(self):
        self.stopped.set()
        self.worker.join(timeout=5)
