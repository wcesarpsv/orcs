import threading
from types import SimpleNamespace

import pytest
from pubsub import pub

import sender_panel
from jackpot_mesh import Jackpot, TH01, TM01

KEY = b'T' * 32


class Radio:
    def __init__(self):
        self.myInfo = SimpleNamespace(my_node_num=int(TH01[1:], 16))
        self.isConnected = threading.Event()
        self.isConnected.set()
        self.closed = False

    def close(self):
        self.closed = True


class Clock:
    def __init__(self, interface):
        self.interface = interface
        self.peer_key = KEY
        self.changed = threading.Event()
        self.requests = 0
        self.closed = False

    def synchronize(self):
        pytest.fail('Publisher must never wait for clock confirmation')

    def request_sync(self):
        self.requests += 1

    def on_receive(self, packet, interface):
        pass

    def close(self):
        self.closed = True


def report(text):
    return {'from': int(TM01[1:], 16), 'to': int(TH01[1:], 16),
            'pkiEncrypted': True, 'publicKey': KEY, 'decoded': {'text': text}}


@pytest.mark.parametrize('radio_ack', [True, False])
def test_bridge_report_succeeds_even_without_clock_or_delivery_ack(monkeypatch, radio_ack):
    radio = Radio()
    clock = Clock(radio)
    monkeypatch.setattr(sender_panel, 'fetch_api', lambda: Jackpot(80, 14, 14, 1797898588, 1797898888))

    def send(interface, jackpot, sequence, timeout, on_queued):
        on_queued(123)
        pub.sendMessage('meshtastic.receive.text', interface=radio,
                        packet=report(f'JP1ACK;SEQ={sequence};STATE=RADIO_TX_OK;RJone=80;RJtwo=14;RJthree=14'))
        return radio_ack

    monkeypatch.setattr(sender_panel, 'send_once', send)
    assert sender_panel.send_to_panel(SimpleNamespace(), radio, clock)
    assert clock.requests == 0


def test_clock_unset_requests_background_help_without_synchronizing(monkeypatch):
    radio = Radio()
    clock = Clock(radio)
    monkeypatch.setattr(sender_panel, 'fetch_api', lambda: Jackpot(80, 14, 14, 1797898588, 1797898888))

    def send(interface, jackpot, sequence, timeout, on_queued):
        on_queued(123)
        pub.sendMessage('meshtastic.receive.text', interface=radio,
                        packet=report('JP1ERR;ID=123;CODE=CLOCK_UNSET;NOW=0;GEN=1797898588;EXP=1797898888;LEN=86;TAIL=00'))
        return True

    monkeypatch.setattr(sender_panel, 'send_once', send)
    assert not sender_panel.send_to_panel(SimpleNamespace(), radio, clock)
    assert clock.requests == 1


def test_invalid_api_still_prevents_transmission(monkeypatch):
    radio = Radio()
    clock = Clock(radio)

    def blocked():
        raise ValueError('API blocked transmission')

    monkeypatch.setattr(sender_panel, 'fetch_api', blocked)
    monkeypatch.setattr(sender_panel, 'send_once', lambda *a, **k: pytest.fail('must not send invalid API data'))
    with pytest.raises(ValueError, match='API blocked'):
        sender_panel.send_to_panel(SimpleNamespace(), radio, clock)


def test_loop_retries_failed_delivery_without_new_sync_gate(monkeypatch):
    radio = Radio()
    clock = Clock(radio)
    calls = []
    ticks = iter(range(0, 10000, 240))
    monkeypatch.setattr(sender_panel.sys, 'argv', ['sender_panel.py', '--loop'])
    monkeypatch.setattr(sender_panel, 'connect', lambda args: radio)
    monkeypatch.setattr(sender_panel, 'MeshClock', lambda interface: clock)
    monkeypatch.setattr(sender_panel, 'time', SimpleNamespace(monotonic=lambda: next(ticks), sleep=lambda duration: None))

    def send(args, interface, service):
        calls.append(interface)
        if len(calls) == 3:
            raise KeyboardInterrupt
        return False

    monkeypatch.setattr(sender_panel, 'send_to_panel', send)
    assert sender_panel.main() == 0
    assert len(calls) == 3
    assert clock.requests == 1
    assert radio.closed and clock.closed
