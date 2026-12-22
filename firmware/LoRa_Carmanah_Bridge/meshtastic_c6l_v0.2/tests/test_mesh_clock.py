import base64
import time
from types import SimpleNamespace

import pytest

from mesh_clock import MeshClock, authenticated_peer, TH01, TM01
from sender_panel import send_to_panel

KEY = b'T' * 32
NONCE = 'AB' * 16


def packet(text):
    return {'from': int(TM01[1:], 16), 'to': int(TH01[1:], 16),
            'pkiEncrypted': True, 'publicKey': base64.b64encode(KEY).decode(),
            'decoded': {'text': text}}


class Radio:
    def __init__(self):
        self.nodes = {TM01: {'user': {'publicKey': KEY}}}
        self.sent = []

    def sendText(self, text, **kwargs):
        self.sent.append((text, kwargs))


@pytest.fixture
def clock():
    radio = Radio()
    service = MeshClock(radio)
    yield service
    service.close()


@pytest.mark.parametrize('field,value', [('from', 42), ('to', 0xffffffff),
    ('pkiEncrypted', False), ('viaMqtt', True), ('publicKey', b'X' * 32)])
def test_clock_requires_authenticated_radio_peer(field, value):
    p = packet(f'JPT1;NONCE={NONCE}')
    assert authenticated_peer(p, KEY)
    p[field] = value
    assert not authenticated_peer(p, KEY)


def test_current_utc_and_confirmed_round_trip(clock):
    clock.handle(f'JPT1;NONCE={NONCE}', time.monotonic())
    text, options = clock.interface.sent[-1]
    assert text.startswith(f'JPT1;NONCE={NONCE};UTC=')
    assert abs(int(text.rsplit('=', 1)[1]) - time.time()) < 2
    assert options['destinationId'] == TM01
    assert not clock.ready.is_set()
    clock.handle(f'JPT1ACK;NONCE={NONCE};UTC={int(time.time())}', time.monotonic())
    assert clock.ready.is_set()
    assert clock.pending is None


def test_old_wrong_and_unsolicited_ack_cannot_confirm(clock):
    clock.handle(f'JPT1ACK;NONCE={NONCE};UTC={int(time.time())}', time.monotonic())
    assert not clock.ready.is_set()
    clock.handle(f'JPT1;NONCE={NONCE}', time.monotonic())
    clock.handle(f'JPT1ACK;NONCE={"CD" * 16};UTC={int(time.time())}', time.monotonic())
    assert not clock.ready.is_set()
    clock.pending = (NONCE, time.monotonic() - 61)
    clock.handle(f'JPT1ACK;NONCE={NONCE};UTC={int(time.time())}', time.monotonic())
    assert not clock.ready.is_set()


def test_delayed_queue_and_duplicate_challenge(clock):
    clock.handle(f'JPT1;NONCE={NONCE}', time.monotonic() - 11)
    assert not clock.interface.sent
    clock.handle(f'JPT1;NONCE={NONCE}', time.monotonic())
    clock.handle(f'JPT1;NONCE={NONCE}', time.monotonic())
    assert len(clock.interface.sent) == 1


def test_callback_ignores_other_interface(clock):
    clock.on_receive(packet(f'JPT1;NONCE={NONCE}'), Radio())
    assert clock.queue.empty()


def test_boot_request_processed_while_publisher_idle(clock):
    clock.on_receive(packet(f'JPT1;NONCE={NONCE}'), clock.interface)
    deadline = time.monotonic() + 2
    while not clock.interface.sent and time.monotonic() < deadline:
        time.sleep(0.01)
    assert clock.interface.sent


def test_background_request_is_nonblocking_and_rate_limited(clock):
    started = time.monotonic()
    clock.request_sync()
    assert time.monotonic() - started < 0.2
    deadline = time.monotonic() + 2
    while not clock.interface.sent and time.monotonic() < deadline:
        time.sleep(0.01)
    assert clock.interface.sent[0][0] == 'JPT1;GET'
    clock.close()
    clock.probe_if_due()
    assert len(clock.interface.sent) == 1
    clock.next_probe_at = time.monotonic() - 1
    clock.probe_if_due()
    assert len(clock.interface.sent) == 2
    assert not clock.ready.is_set()


def test_background_probes_stop_after_confirmed_sync(clock):
    clock.close()
    clock.request_sync()
    clock.probe_if_due()
    clock.handle(f'JPT1;NONCE={NONCE}', time.monotonic())
    clock.handle(f'JPT1ACK;NONCE={NONCE};UTC={int(time.time())}', time.monotonic())
    count = len(clock.interface.sent)
    clock.next_probe_at = 0
    clock.probe_if_due()
    assert len(clock.interface.sent) == count
    assert clock.ready.is_set()


def test_missing_peer_key():
    radio = Radio()
    radio.nodes = {}
    with pytest.raises(ValueError):
        MeshClock(radio)


def test_publisher_sends_repeatedly_without_clock_ack(monkeypatch):
    import sender_panel
    from jackpot_mesh import Jackpot
    from pubsub import pub

    class Peer(Radio):
        def __init__(self):
            super().__init__()
            self.myInfo = SimpleNamespace(my_node_num=int(TH01[1:], 16))

        def sendText(self, text, **kwargs):
            super().sendText(text, **kwargs)

    radio = Peer()
    service = MeshClock(radio)
    pub.subscribe(service.on_receive, 'meshtastic.receive.text')
    fetched = []

    def fetch():
        assert service.last_synced is None
        fetched.append(True)
        return Jackpot(70, 20, 10, int(time.time()), int(time.time()) + 300)

    def send(interface, jackpot, sequence, timeout, on_queued):
        assert fetched
        on_queued(123)
        report = packet(f'JP1ACK;SEQ={sequence};STATE=RADIO_TX_OK;RJone=70;RJtwo=20;RJthree=10')
        pub.sendMessage('meshtastic.receive.text', packet=report, interface=radio)
        return True

    monkeypatch.setattr(sender_panel, 'fetch_api', fetch)
    monkeypatch.setattr(sender_panel, 'send_once', send)
    try:
        assert send_to_panel(SimpleNamespace(), radio, service)
        assert send_to_panel(SimpleNamespace(), radio, service)
        assert len(fetched) == 2
        assert service.last_synced is None
        assert not service.ready.is_set()
    finally:
        pub.unsubscribe(service.on_receive, 'meshtastic.receive.text')
        service.close()
