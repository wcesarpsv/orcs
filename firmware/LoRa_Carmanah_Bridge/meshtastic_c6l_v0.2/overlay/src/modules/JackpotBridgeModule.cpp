#include "configuration.h"
#if defined(ORCS_JACKPOT_BRIDGE) && defined(M5STACK_UNITC6L)
#include "BenchProtocol.h"
#include "DirectRadioFrame.h"
#include "JackpotBridgeModule.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "RTC.h"
#include "Throttle.h"
#include "concurrency/LockGuard.h"
#include "esp_ieee802154.h"
#include "esp_random.h"
#include "graphics/ScreenFonts.h"
#include "graphics/SharedUIDisplay.h"
#include <atomic>
#include <cstdio>
#include <cstring>

namespace
{
std::atomic<int> txResult{0};
std::atomic<bool> needsReceive{false};
const char *IDS[] = {"one", "two", "three"};
} // namespace

extern "C" void IRAM_ATTR esp_ieee802154_transmit_done(const uint8_t *, const uint8_t *ack, esp_ieee802154_frame_info_t *)
{
    if (ack)
        esp_ieee802154_receive_handle_done(ack);
    txResult.store(1);
    needsReceive.store(true);
}

extern "C" void IRAM_ATTR esp_ieee802154_transmit_failed(const uint8_t *, esp_ieee802154_tx_error_t error)
{
    txResult.store(-int(error) - 1);
    needsReceive.store(true);
}

extern "C" void IRAM_ATTR esp_ieee802154_receive_done(uint8_t *frame, esp_ieee802154_frame_info_t *)
{
    esp_ieee802154_receive_handle_done(frame);
    needsReceive.store(true);
}

JackpotBridgeModule::JackpotBridgeModule()
    : SinglePortModule("jackpot-bridge", meshtastic_PortNum_TEXT_MESSAGE_APP), OSThread("JackpotBridge", 50)
{
    if (!preferences.begin("orcs-jp1", false)) {
        fault = true;
        status = "NVS ERROR";
        return;
    }
    const size_t keySize = preferences.getBytesLength("th01-key");
    if (keySize != 0 && keySize != sizeof(pinnedKey)) {
        fault = true;
        status = "KEY ERROR";
        return;
    }
    if (keySize == sizeof(pinnedKey)) {
        pinned = preferences.getBytes("th01-key", pinnedKey, sizeof(pinnedKey)) == sizeof(pinnedKey);
        fault = !pinned;
    }
    lastSequence = preferences.getULong64("sequence", 0);
    LOG_INFO("JPBRIDGE v0.2.3 ready; sender=92560428 receiver=f115b064 CH12 "
             "PAN3332 pinned=%d",
             pinned);
}

bool JackpotBridgeModule::saveIdentity(const meshtastic_MeshPacket &mp, uint64_t sequence)
{
    if (pinned && std::memcmp(pinnedKey, mp.public_key.bytes, sizeof(pinnedKey))) {
        LOG_WARN("JPBRIDGE rejected: TH01 public key changed");
        return false;
    }
    if (!pinned) {
        if (preferences.putBytes("th01-key", mp.public_key.bytes, sizeof(pinnedKey)) != sizeof(pinnedKey))
            return false;
        std::memcpy(pinnedKey, mp.public_key.bytes, sizeof(pinnedKey));
        pinned = true;
        LOG_INFO("JPBRIDGE pinned TH01 key from first verified clock/jackpot exchange");
    }
    if (preferences.putULong64("sequence", sequence) != sizeof(sequence))
        return false;
    lastSequence = sequence;
    return true;
}

ProcessMessage JackpotBridgeModule::handleReceived(const meshtastic_MeshPacket &mp)
{
    const auto &payload = mp.decoded.payload;
    if (payload.size >= 5 && !std::memcmp(payload.bytes, "JPT1;", 5)) {
        concurrency::LockGuard guard(&lock);
        handleTime(mp);
        return ProcessMessage::CONTINUE;
    }
    if (payload.size < 4 || std::memcmp(payload.bytes, "JP1;", 4))
        return ProcessMessage::CONTINUE;
    concurrency::LockGuard guard(&lock);
    if (!orcs::authorizedEnvelope(mp.from, mp.to, nodeDB->getNodeNum(), mp.pki_encrypted, mp.via_mqtt, mp.public_key.size)) {
        LOG_WARN("JPBRIDGE rejected: sender, destination, encryption or radio source");
        return ProcessMessage::CONTINUE;
    }
    if (fault) {
        queueError("BRIDGE_FAULT", mp);
        return ProcessMessage::CONTINUE;
    }
    if (pinned && std::memcmp(pinnedKey, mp.public_key.bytes, sizeof(pinnedKey)))
        return ProcessMessage::CONTINUE;
    orcs::Jackpot incoming;
    const uint32_t now = clockSynced ? getValidTime(RTCQualityDevice) : 0;
    if (!orcs::parseJackpot(payload.bytes, payload.size, incoming)) {
        queueError("FORMAT", mp);
        return ProcessMessage::CONTINUE;
    }
    if (const char *error = orcs::freshnessError(incoming, now)) {
        queueError(error, mp, &incoming);
        return ProcessMessage::CONTINUE;
    }
    if (incoming.sequence <= lastSequence) {
        queueError("REPLAY", mp, &incoming);
        return ProcessMessage::CONTINUE;
    }
    if (!saveIdentity(mp, incoming.sequence)) {
        queueError("KEY_NVS_REJECT", mp, &incoming);
        return ProcessMessage::CONTINUE;
    }
    rejected = false;
    pendingReport[0] = '\0';
    current = incoming;
    valid = true;
    lastRxMs = millis();
    firstRound = true;
    status = "JP RECEIVED";
    LOG_INFO("JPBRIDGE accepted %u/%u/%u seq=%llu exp=%u", current.values[0], current.values[1], current.values[2],
             (unsigned long long)current.sequence, current.expires);
    return ProcessMessage::CONTINUE;
}

void JackpotBridgeModule::requestTime()
{
    uint8_t randomBytes[16];
    esp_fill_random(randomBytes, sizeof(randomBytes));
    for (size_t i = 0; i < sizeof(randomBytes); ++i)
        std::snprintf(timeNonce + i * 2, sizeof(timeNonce) - i * 2, "%02X", randomBytes[i]);
    timeRequestMs = lastTimeAttemptMs = millis();
    timePending = timeRequested = true;
    std::snprintf(pendingReport, sizeof(pendingReport), "JPT1;NONCE=%s", timeNonce);
    status = "SYNC CLOCK";
    LOG_INFO("JPBRIDGE requesting clock from TH01");
}

void JackpotBridgeModule::handleTime(const meshtastic_MeshPacket &mp)
{
    if (fault ||
        !orcs::authorizedEnvelope(mp.from, mp.to, nodeDB->getNodeNum(), mp.pki_encrypted, mp.via_mqtt, mp.public_key.size) ||
        (pinned && std::memcmp(pinnedKey, mp.public_key.bytes, sizeof(pinnedKey))))
        return;
    const auto &payload = mp.decoded.payload;
    if (payload.size == 8 && !std::memcmp(payload.bytes, "JPT1;GET", 8)) {
        if (timePending && Throttle::isWithinTimespanMs(timeRequestMs, orcs::TIME_WINDOW_MS)) {
            std::snprintf(pendingReport, sizeof(pendingReport), "JPT1;NONCE=%s", timeNonce);
        } else {
            std::memcpy(timePeerKey, mp.public_key.bytes, sizeof(timePeerKey));
            requestTime();
        }
        return;
    }
    uint32_t utc = 0;
    if (!timePending || !Throttle::isWithinTimespanMs(timeRequestMs, orcs::TIME_WINDOW_MS) ||
        std::memcmp(timePeerKey, mp.public_key.bytes, sizeof(timePeerKey)) ||
        !orcs::parseTimeReply(payload.bytes, payload.size, timeNonce, utc))
        return;
    timePending = false;
    timeval tv = {};
    tv.tv_sec = utc;
    if (perhapsSetRTC(RTCQualityNTP, &tv, true) != RTCSetResultSuccess || !saveIdentity(mp, lastSequence)) {
        status = "TIME SYNC ERROR";
        return;
    }
    clockSynced = true;
    rejected = false;
    status = "CLOCK SYNC OK";
    std::snprintf(pendingReport, sizeof(pendingReport), "JPT1ACK;NONCE=%s;UTC=%u", timeNonce, getValidTime(RTCQualityDevice));
    LOG_INFO("JPBRIDGE clock synchronized through TH01 utc=%u", getValidTime(RTCQualityDevice));
}

void JackpotBridgeModule::queueError(const char *code, const meshtastic_MeshPacket &mp, const orcs::Jackpot *incoming)
{
    rejected = true;
    status = code;
    char tail[17] = {};
    const size_t count = mp.decoded.payload.size < 8 ? mp.decoded.payload.size : 8;
    for (size_t i = 0; i < count; ++i)
        std::snprintf(tail + i * 2, sizeof(tail) - i * 2, "%02X", mp.decoded.payload.bytes[mp.decoded.payload.size - count + i]);
    std::snprintf(pendingReport, sizeof(pendingReport), "JP1ERR;ID=%u;CODE=%s;NOW=%u;GEN=%u;EXP=%u;LEN=%u;TAIL=%s", mp.id, code,
                  clockSynced ? getValidTime(RTCQualityDevice) : 0, incoming ? incoming->generated : 0,
                  incoming ? incoming->expires : 0, unsigned(mp.decoded.payload.size), tail);
    LOG_WARN("JPBRIDGE %s; last_seq=%llu", pendingReport, (unsigned long long)lastSequence);
}

bool JackpotBridgeModule::initializeRadio()
{
    initialized = true;
    esp_err_t result = esp_ieee802154_enable();
    if (result == ESP_OK)
        result = esp_ieee802154_set_promiscuous(true);
    if (result == ESP_OK)
        result = esp_ieee802154_set_rx_when_idle(true);
    if (result == ESP_OK)
        result = esp_ieee802154_set_channel(12);
    if (result == ESP_OK)
        result = esp_ieee802154_set_panid(0x3332);
    if (result == ESP_OK)
        result = esp_ieee802154_set_short_address(0x0001);
    if (result == ESP_OK)
        result = esp_ieee802154_receive();
    radioReady = result == ESP_OK;
    if (!radioReady) {
        fault = true;
        status = "RADIO INIT ERR";
    }
    LOG_INFO("JPBRIDGE IEEE802154 CH12 PAN3332 init=%d", int(result));
    return radioReady;
}

void JackpotBridgeModule::stopStale()
{
    valid = false;
    nextValue = 3;
    firstRound = false;
    roundOk = false;
    status = "STALE STOP";
    LOG_WARN("JPBRIDGE stale: Carmanah TX stopped");
}

void JackpotBridgeModule::sendReport()
{
    char message[160];
    const int length = std::snprintf(message, sizeof(message), "JP1ACK;SEQ=%llu;STATE=RADIO_TX_OK;RJone=%u;RJtwo=%u;RJthree=%u",
                                     (unsigned long long)round.sequence, round.values[0], round.values[1], round.values[2]);
    if (length <= 0 || size_t(length) >= sizeof(message))
        return;
    sendTextReport(message);
    reportedSequence = round.sequence;
}

void JackpotBridgeModule::sendTextReport(const char *message)
{
    const size_t length = std::strlen(message);
    if (length == 0 || length >= 200)
        return;
    auto *packet = allocDataPacket();
    packet->to = orcs::SENDER;
    packet->want_ack = false;
    packet->hop_limit = 3;
    packet->channel = 0;
    packet->pki_encrypted = true;
    if (pinned) {
        packet->public_key.size = sizeof(pinnedKey);
        std::memcpy(packet->public_key.bytes, pinnedKey, sizeof(pinnedKey));
    } else if (timePending) {
        packet->public_key.size = sizeof(timePeerKey);
        std::memcpy(packet->public_key.bytes, timePeerKey, sizeof(timePeerKey));
    }
    packet->decoded.payload.size = length;
    std::memcpy(packet->decoded.payload.bytes, message, length);
    service->sendToMesh(packet, RX_SRC_LOCAL, true);
    LOG_INFO("JPBRIDGE sent application report: %s", message);
}

int32_t JackpotBridgeModule::runOnce()
{
    concurrency::LockGuard guard(&lock);
    if (pendingReport[0]) {
        sendTextReport(pendingReport);
        pendingReport[0] = '\0';
    }
    if (fault)
        return 1000;
    if (!clockSynced && pinned && millis() >= 15000 &&
        (!timeRequested || !Throttle::isWithinTimespanMs(lastTimeAttemptMs, 90000))) {
        std::memcpy(timePeerKey, pinnedKey, sizeof(timePeerKey));
        requestTime();
    }
    const uint32_t now = clockSynced ? getValidTime(RTCQualityDevice) : 0;
    if (valid && !Throttle::isWithinTimespanMs(lastRxMs, orcs::PANEL_HOLD_MS))
        stopStale();
    const int outcome = txResult.exchange(0);
    if (outcome) {
        busy = false;
        if (outcome == 1) {
            ++txOk;
            status = valid ? "RADIO TX OK" : "STALE STOP";
        } else {
            ++txFailed;
            roundOk = false;
            status = "RADIO TX RETRY";
        }
        LOG_INFO("JPBRIDGE Carmanah TX result=%d ok=%u fail=%u", outcome, txOk, txFailed);
        if (nextValue >= 3 && roundOk && valid && Throttle::isWithinTimespanMs(roundRxMs, orcs::PANEL_HOLD_MS) &&
            round.sequence != reportedSequence)
            sendReport();
    }
    if (busy && !Throttle::isWithinTimespanMs(lastTxMs, 3000)) {
        fault = true;
        status = "RADIO TIMEOUT";
        LOG_ERROR("JPBRIDGE TX timeout: restart required; frame buffer retained");
        return 1000;
    }
    if (busy)
        return 50;
    if (radioReady && needsReceive.exchange(false)) {
        const esp_err_t result = esp_ieee802154_receive();
        if (result != ESP_OK) {
            fault = true;
            status = "RADIO RX ERROR";
            LOG_ERROR("JPBRIDGE rearm error=%d", int(result));
            return 1000;
        }
    }
    if (!valid) {
        if (!initialized && !rejected)
            status = now ? "WAIT JACKPOT" : "SYNC CLOCK";
        return 100;
    }
    if (!initialized && !initializeRadio())
        return 1000;
    if (nextValue < 3 && !Throttle::isWithinTimespanMs(roundRxMs, orcs::PANEL_HOLD_MS)) {
        nextValue = 3;
        roundOk = false;
    }
    if (nextValue >= 3 && (firstRound || !Throttle::isWithinTimespanMs(lastRoundMs, 5000))) {
        round = current;
        roundRxMs = lastRxMs;
        nextValue = 0;
        roundOk = true;
        firstRound = false;
        lastRoundMs = millis();
    }
    if (nextValue < 3 && (lastTxMs == 0 || !Throttle::isWithinTimespanMs(lastTxMs, 1500))) {
        char message[48];
        const uint8_t index = nextValue++;
        if (!benchBuildRJ(IDS[index], round.values[index], message, sizeof(message)) ||
            !buildDirectRadioFrame(message, radioSequence++, frame, sizeof(frame))) {
            fault = true;
            status = "FRAME ERROR";
            return 1000;
        }
        busy = true;
        lastTxMs = millis();
        const esp_err_t result = esp_ieee802154_transmit(frame, true);
        LOG_INFO("JPBRIDGE Carmanah TX %s start=%d", message, int(result));
        if (result != ESP_OK) {
            busy = false;
            roundOk = false;
            ++txFailed;
            needsReceive.store(true);
            status = "RADIO TX RETRY";
        }
    }
    return 50;
}

#if HAS_SCREEN
void JackpotBridgeModule::drawFrame(OLEDDisplay *display, OLEDDisplayUiState *, int16_t x, int16_t y)
{
    concurrency::LockGuard guard(&lock);
    display->setTextAlignment(TEXT_ALIGN_LEFT);
    display->setFont(FONT_SMALL);
    char line[48];
    std::snprintf(line, sizeof(line), "JP %u/%u/%u", current.values[0], current.values[1], current.values[2]);
    display->drawString(x, y, line);
    display->drawString(x, y + 12, status);
    std::snprintf(line, sizeof(line), "OK %u E %u", txOk, txFailed);
    display->drawString(x, y + 24, line);
}
#endif
#endif
