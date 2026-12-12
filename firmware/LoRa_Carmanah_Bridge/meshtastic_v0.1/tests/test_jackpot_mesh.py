import copy
from types import SimpleNamespace
from unittest.mock import Mock, patch

import pytest

from jackpot_mesh import Jackpot, TM01, TH01, parse_api, parse_frame, require_node, send_once

NOW = 1797096707
GOOD = {"schema_version": 1, "status": "ok", "transmit_allowed": True,
        "generated_at_unix": NOW, "expires_at_unix": NOW + 300,
        "values": {"lotto_max": 70, "gold_ball": 20, "maxmillions": 10}}


def test_api_to_frame_round_trip_and_zero_maxmillions():
    data = copy.deepcopy(GOOD)
    data["values"]["maxmillions"] = 0
    jackpot = parse_api(data, NOW)
    assert parse_frame(jackpot.text(44), NOW) == (jackpot, 44)
    assert jackpot.values == (70, 20, 0)
    assert len(jackpot.text(1797096707000000000).encode()) < 200


@pytest.mark.parametrize("changes", [
    {"status": "error"}, {"transmit_allowed": False}, {"transmit_allowed": "true"},
    {"schema_version": 2}, {"expires_at_unix": NOW},
    {"generated_at_unix": NOW + 31}, {"expires_at_unix": NOW + 301},
    {"values": {"lotto_max": True, "gold_ball": 20, "maxmillions": 0}},
    {"values": {"lotto_max": 0, "gold_ball": 20, "maxmillions": 0}},
    {"values": {"lotto_max": 70, "gold_ball": 20, "maxmillions": 201}},
    {"values": {"lotto_max": 70, "gold_ball": 20}},
])
def test_blocked_invalid_and_expired_api(changes):
    with pytest.raises(ValueError):
        parse_api({**GOOD, **changes}, NOW)


def test_receiver_rejects_expired_and_malformed():
    text = parse_api(GOOD, NOW).text(1)
    with pytest.raises(ValueError):
        parse_frame(text, NOW + 300)
    with pytest.raises(ValueError):
        parse_frame(text + ";injected=1", NOW)


def test_wrong_radio_is_rejected():
    interface = SimpleNamespace(myInfo=SimpleNamespace(my_node_num=int(TM01[1:], 16)))
    with pytest.raises(ValueError):
        require_node(interface, TH01)


def fake_radio(sender, reason=None):
    interface = Mock()
    interface.nodes = {TM01: {"user": {"publicKey": "test-public-key"}}}
    def send_text(text, **kwargs):
        kwargs["onResponse"]({"from": int(sender[1:], 16),
                              "decoded": {"routing": {} if reason is None else {"errorReason": reason}}})
        return SimpleNamespace(id=123)
    interface.sendText.side_effect = send_text
    return interface


@pytest.mark.parametrize("sender,reason,expected", [
    (TM01, None, True), (TH01, None, False), (TM01, "NO_ROUTE", False)])
def test_ack_must_come_from_destination(sender, reason, expected):
    interface = fake_radio(sender, reason)
    with patch("jackpot_mesh.time.time", return_value=NOW):
        assert send_once(interface, parse_api(GOOD, NOW), 8, 1) is expected
    assert interface.sendText.call_args.kwargs["destinationId"] == TM01
    assert interface.sendText.call_args.kwargs["wantAck"] is True


def test_missing_peer_key_prevents_send():
    interface = fake_radio(TM01)
    interface.nodes = {}
    with patch("jackpot_mesh.time.time", return_value=NOW), pytest.raises(ValueError):
        send_once(interface, parse_api(GOOD, NOW), 1, 1)
    interface.sendText.assert_not_called()


def test_expired_snapshot_never_sent():
    interface = fake_radio(TM01)
    with patch("jackpot_mesh.time.time", return_value=NOW + 301), pytest.raises(ValueError):
        send_once(interface, parse_api(GOOD, NOW), 1, 1)
    interface.sendText.assert_not_called()


def test_queued_callback_exposes_id_for_diagnostic_correlation():
    interface = fake_radio(TM01)
    callback = Mock()
    with patch("jackpot_mesh.time.time", return_value=NOW):
        assert send_once(interface, parse_api(GOOD, NOW), 1, 1, on_queued=callback)
    callback.assert_called_once_with(123)
