import copy
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from sender_panel import TH01, TM01, matches_report, matching_error

REPORT = {"from": int(TM01[1:], 16), "to": int(TH01[1:], 16), "pkiEncrypted": True,
          "decoded": {"text": "JP1ACK;SEQ=123;STATE=RADIO_TX_OK;RJone=70;RJtwo=20;RJthree=10"}}


def test_valid_report():
    assert matches_report(REPORT, 123, (70, 20, 10))


@pytest.mark.parametrize("field,value", [("from", 42), ("to", 0xffffffff), ("pkiEncrypted", False)])
def test_invalid_sender_or_unencrypted_report(field, value):
    packet = copy.deepcopy(REPORT)
    packet[field] = value
    assert not matches_report(packet, 123, (70, 20, 10))


def test_old_or_wrong_values_report():
    assert not matches_report(REPORT, 124, (70, 20, 10))
    assert not matches_report(REPORT, 123, (70, 20, 11))


def test_radio_ack_is_not_application_report():
    assert not matches_report({"from": int(TM01[1:], 16), "decoded": {"routing": {}}}, 123, (70, 20, 10))


def test_failure_or_trailing_data():
    for text in (REPORT["decoded"]["text"] + ";extra", REPORT["decoded"]["text"].replace("RADIO_TX_OK", "RADIO_TX_FAILED")):
        packet = copy.deepcopy(REPORT)
        packet["decoded"]["text"] = text
        assert not matches_report(packet, 123, (70, 20, 10))


def error_report():
    return {**REPORT, "decoded": {"text": "JP1ERR;ID=456;CODE=CLOCK_BEHIND;NOW=1797099851;GEN=1797099939;EXP=1797100239;LEN=91;TAIL=303030"}}


def test_correlated_error_report():
    error = matching_error(error_report(), 456)
    assert error["code"] == "CLOCK_BEHIND"
    assert error["generated"] - error["now"] == 88
    assert matching_error(error_report(), 457) is None
    assert matching_error(error_report(), None) is None


@pytest.mark.parametrize("field,value", [("from", 42), ("to", 0xffffffff), ("pkiEncrypted", False)])
def test_error_report_needs_authenticated_sender(field, value):
    packet = error_report()
    packet[field] = value
    assert matching_error(packet, 456) is None

