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
    LOG_INFO("JPBRIDGE v0.2 ready; sender=92560428 receiver=f115b064 CH12 "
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
        LOG_INFO("JPBRIDGE pinned TH01 key from first valid encrypted jackpot");
    }
    if (preferences.putULong64("sequence", sequence) != sizeof(sequence))
        return false;
    lastSequence = sequence;
    return true;
}

ProcessMessage JackpotBridgeModule::handleReceived(const meshtastic_MeshPacket &mp)
{
    const auto &payload = mp.decoded.payload;
    if (payload.size < 4 || std::memcmp(payload.bytes, "JP1;", 4))
        return ProcessMessage::CONTINUE;
    concurrency::LockGuard guard(&lock);
    if (fault ||
        !orcs::authorizedEnvelope(mp.from, mp.to, nodeDB->getNodeNum(), mp.pki_encrypted, mp.via_mqtt, mp.public_key.size)) {
        LOG_WARN("JPBRIDGE rejected: sender, destination, encryption or radio source");
        return ProcessMessage::CONTINUE;
    }
    orcs::Jackpot incoming;
    const uint32_t now = getValidTime(RTCQualityDevice);
    if (!orcs::parseJackpot(payload.bytes, payload.size, incoming) || !orcs::isFresh(incoming, now) ||
        incoming.sequence <= lastSequence) {
        LOG_WARN("JPBRIDGE rejected: malformed/expired/replayed jackpot or clock "
                 "unset (time=%u)",
                 now);
        return ProcessMessage::CONTINUE;
    }
    if (!saveIdentity(mp, incoming.sequence)) {
        status = "KEY/NVS REJECT";
        return ProcessMessage::CONTINUE;
    }
    current = incoming;
    valid = true;
    lastRxMs = millis();
    firstRound = true;
    status = "JP RECEIVED";
    LOG_INFO("JPBRIDGE accepted %u/%u/%u seq=%llu exp=%u", current.values[0], current.values[1], current.values[2],
             (unsigned long long)current.sequence, current.expires);
    return ProcessMessage::CONTINUE;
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
    auto *packet = allocDataPacket();
    packet->to = orcs::SENDER;
    packet->want_ack = false;
    packet->hop_limit = 3;
    packet->channel = 0;
    packet->pki_encrypted = true;
    packet->public_key.size = sizeof(pinnedKey);
    std::memcpy(packet->public_key.bytes, pinnedKey, sizeof(pinnedKey));
    packet->decoded.payload.size = length;
    std::memcpy(packet->decoded.payload.bytes, message, length);
    service->sendToMesh(packet, RX_SRC_LOCAL, true);
    reportedSequence = round.sequence;
    LOG_INFO("JPBRIDGE sent application report: %s", message);
}

int32_t JackpotBridgeModule::runOnce()
{
    concurrency::LockGuard guard(&lock);
    if (fault)
        return 1000;
    const uint32_t now = getValidTime(RTCQualityDevice);
    if (valid && (!orcs::isFresh(current, now) || !Throttle::isWithinTimespanMs(lastRxMs, 300000)))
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
        if (nextValue >= 3 && roundOk && valid && orcs::isFresh(round, now) && round.sequence != reportedSequence)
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
        if (!initialized)
            status = now ? "WAIT JACKPOT" : "SET CLOCK";
        return 100;
    }
    if (!initialized && !initializeRadio())
        return 1000;
    if (nextValue < 3 && !orcs::isFresh(round, now)) {
        nextValue = 3;
        roundOk = false;
    }
    if (nextValue >= 3 && (firstRound || !Throttle::isWithinTimespanMs(lastRoundMs, 5000))) {
        round = current;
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
