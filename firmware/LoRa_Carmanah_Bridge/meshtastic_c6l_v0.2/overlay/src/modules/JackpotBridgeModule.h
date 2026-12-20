#pragma once
#include "configuration.h"
#if defined(ORCS_JACKPOT_BRIDGE) && defined(M5STACK_UNITC6L)
#include "JackpotProtocol.h"
#include "JackpotTimeProtocol.h"
#include "SinglePortModule.h"
#include "concurrency/Lock.h"
#include "concurrency/OSThread.h"
#include <Preferences.h>

class JackpotBridgeModule : public SinglePortModule, private concurrency::OSThread
{
  public:
    JackpotBridgeModule();
#if HAS_SCREEN
    void drawFrame(OLEDDisplay *display, OLEDDisplayUiState *state, int16_t x, int16_t y) override;
#endif

  protected:
    ProcessMessage handleReceived(const meshtastic_MeshPacket &mp) override;
    int32_t runOnce() override;
    bool wantUIFrame() override { return true; }

  private:
    bool initializeRadio();
    bool saveIdentity(const meshtastic_MeshPacket &mp, uint64_t sequence);
    void sendReport();
    void sendTextReport(const char *message);
    void queueError(const char *code, const meshtastic_MeshPacket &mp, const orcs::Jackpot *incoming = nullptr);
    void stopStale();
    void requestTime();
    void handleTime(const meshtastic_MeshPacket &mp);
    concurrency::Lock lock;
    Preferences preferences;
    orcs::Jackpot current, round;
    uint8_t pinnedKey[32] = {};
    uint8_t frame[128] = {};
    char pendingReport[196] = {};
    char timeNonce[33] = {};
    uint8_t timePeerKey[32] = {};
    uint32_t timeRequestMs = 0, lastTimeAttemptMs = 0;
    bool timePending = false, timeRequested = false, clockSynced = false;
    uint64_t lastSequence = 0, reportedSequence = 0;
    uint32_t lastRxMs = 0, roundRxMs = 0, lastRoundMs = 0, lastTxMs = 0;
    uint32_t txOk = 0, txFailed = 0;
    uint8_t radioSequence = 1, nextValue = 3;
    bool initialized = false, radioReady = false, valid = false, busy = false, pinned = false, fault = false;
    bool firstRound = false, roundOk = false, rejected = false;
    const char *status = "WAIT JACKPOT";
};
#endif
