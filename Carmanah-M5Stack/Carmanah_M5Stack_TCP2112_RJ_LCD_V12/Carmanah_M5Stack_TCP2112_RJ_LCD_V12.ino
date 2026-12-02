#include <Arduino.h>
#include <ETH.h>
#include <Preferences.h>
#include <M5UnitLCD.h>
#include <esp_eth.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

// ======================================================
// CARMANAH TCP 2112 RJ DECODER V11
// Hardware: M5Stack Unit PoE-P4
// Serial Monitor: 115200 baud
// ======================================================

// ---------------- Ethernet / IP101 --------------------
#define ETH_PHY_TYPE   ETH_PHY_IP101
#define ETH_PHY_ADDR   1
#define ETH_PHY_MDC    31
#define ETH_PHY_MDIO   52
#define ETH_PHY_POWER  51
#define ETH_CLK_MODE   EMAC_CLK_EXT_IN

// ---------------- RGB LED (common anode) --------------
// LOW = color ON, HIGH = color OFF
#define LED_RED_PIN    17
#define LED_GREEN_PIN  15
#define LED_BLUE_PIN   16

// Unit LCD 1.14 inch (I2C 0x3E) on PoE-P4 CUSTOM Grove connector
// PoE-P4 yellow = GPIO53 (SDA), white = GPIO54 (SCL).
#define LCD_SDA_PIN 53
#define LCD_SCL_PIN 54
M5UnitLCD unitLCD;
static bool lcdReady = false;
static uint32_t lastLcdDraw = 0;

// ---------------- Test settings -----------------------
#define CARMANAH_TCP_PORT       2112
#define CARMANAH_UDP_PORT       8001
#define START_AFTER_IP_MS       2000UL
#define DHCP_TIMEOUT_MS         30000UL
#define TEST_TIMEOUT_MS         300000UL   // 5 minutes
#define STATUS_INTERVAL_MS      30000UL
#define TCP_LOG_LIMIT           30UL
#define PAYLOAD_DUMP_LIMIT       512UL

// ======================================================
// STATE
// ======================================================

volatile bool ethConnected       = false;
volatile bool gotIP              = false;
volatile bool dhcpSucceeded      = false;
volatile bool snifferStarted     = false;
volatile bool snifferError       = false;

volatile bool anyTrafficDetected = false;
volatile bool udp8001Detected    = false;
volatile bool multicastDetected  = false;
volatile bool tcp2112Detected    = false;
volatile bool rjDetected         = false;
volatile bool rsDetected         = false;

volatile uint64_t totalFrames    = 0;
volatile uint64_t ipv4Frames     = 0;
volatile uint64_t udp8001Frames  = 0;
volatile uint64_t tcp2112Frames  = 0;
volatile uint64_t allTcpFrames   = 0;
volatile uint64_t tcpSynFrames   = 0;
volatile uint64_t tcpRstFrames   = 0;
volatile uint32_t lastTcp2112At  = 0;
volatile uint64_t rjFrames       = 0;
volatile uint64_t tcp2112PayloadFrames = 0;
volatile uint64_t tcp2112PayloadBytes = 0;

unsigned long linkUpAt           = 0;
unsigned long gotIpAt            = 0;
unsigned long snifferStartedAt   = 0;

bool testTimedOut                = false;
bool timeoutMessagePrinted       = false;

// ======================================================
// RGB LED
// ======================================================

void setRGB(bool red, bool green, bool blue)
{
  digitalWrite(LED_RED_PIN,   red   ? LOW : HIGH);
  digitalWrite(LED_GREEN_PIN, green ? LOW : HIGH);
  digitalWrite(LED_BLUE_PIN,  blue  ? LOW : HIGH);
}

void ledOff()     { setRGB(false, false, false); }
void ledRed()     { setRGB(true,  false, false); }
void ledGreen()   { setRGB(false, true,  false); }
void ledBlue()    { setRGB(false, false, true ); }
void ledYellow()  { setRGB(true,  true,  false); }
void ledOrange()  { setRGB(true,  true,  false); }
void ledPurple()  { setRGB(true,  false, true ); }
void ledCyan()    { setRGB(false, true,  true ); }
void ledWhite()   { setRGB(true,  true,  true ); }

// ======================================================
// HELPERS
// ======================================================

void printIPBytes(const uint8_t *address)
{
  Serial.printf(
    "%u.%u.%u.%u",
    address[0], address[1], address[2], address[3]
  );
}

bool isCarmanahMulticast(const uint8_t *address)
{
  return (
    address[0] == 239 &&
    address[1] == 192 &&
    address[2] == 1
  );
}

bool containsText(
  const uint8_t *data,
  uint32_t length,
  const char *text
)
{
  uint32_t textLength = strlen(text);

  if (textLength == 0 || length < textLength)
    return false;

  for (uint32_t i = 0; i <= length - textLength; i++)
  {
    bool match = true;

    for (uint32_t j = 0; j < textLength; j++)
    {
      if (data[i + j] != (uint8_t)text[j])
      {
        match = false;
        break;
      }
    }

    if (match)
      return true;
  }

  return false;
}

void printPayloadASCII(const uint8_t *data, uint32_t length)
{
  uint32_t maximum = length;

  if (maximum > 200)
    maximum = 200;

  for (uint32_t i = 0; i < maximum; i++)
  {
    char character = (char)data[i];

    if (character >= 32 && character <= 126)
      Serial.print(character);
    else
      Serial.print('.');
  }

  if (length > maximum)
    Serial.print("...");

  Serial.println();
}

void printPayloadHEX(const uint8_t *data, uint32_t length)
{
  uint32_t shown = length > PAYLOAD_DUMP_LIMIT ? PAYLOAD_DUMP_LIMIT : length;
  for (uint32_t i = 0; i < shown; i += 16)
  {
    Serial.printf("%04lX  ", (unsigned long)i);
    for (uint32_t j = 0; j < 16; j++)
    {
      if (i + j < shown) Serial.printf("%02X ", data[i + j]);
      else Serial.print("   ");
    }
    Serial.print(" |");
    for (uint32_t j = 0; j < 16 && i + j < shown; j++)
    {
      uint8_t c = data[i + j];
      Serial.write((c >= 32 && c <= 126) ? c : '.');
    }
    Serial.println("|");
  }
  if (length > shown) Serial.printf("[TRUNCATED: %lu of %lu bytes]\n",
      (unsigned long)shown, (unsigned long)length);
}

// RJ frames observed in Pharmacy_Good_2.pcapng:
// :0f0bRJthree$0;:0e86RJtwo$28;:0e66RJone$20;
// Each RJ value is terminated by ';'. This decoder accepts reordered frames,
// repeated TCP payloads, and fragments split across consecutive payloads.
// A small rolling window is used; for fully out-of-order TCP streams,
// TCP sequence-number reassembly would be required.
static char rjWindow[512] = {0};
static size_t rjUsed = 0;
static int jackpotValues[3] = {-1, -1, -1};
static const char *rjNames[3] = {"RJone", "RJtwo", "RJthree"};
static uint32_t rjUpdates = 0;

void inspectRJ2112(const uint8_t *data, uint32_t len) {
  for (uint32_t i = 0; i < len; ++i) {
    char c = (char)data[i];
    if (c < 32 || c > 126) continue;
    if (rjUsed >= sizeof(rjWindow) - 1) {
      memmove(rjWindow, rjWindow + 256, rjUsed - 256);
      rjUsed -= 256;
    }
    rjWindow[rjUsed++] = c;
    rjWindow[rjUsed] = 0;
  }
  bool changed = false;
  for (int j = 0; j < 3; ++j) {
    char *p = rjWindow;
    while ((p = strstr(p, rjNames[j])) != nullptr) {
      const char *d = p + strlen(rjNames[j]);
      if (*d != '$') { p = (char *)d; continue; }
      ++d;
      if (*d < '0' || *d > '9') { p = (char *)d; continue; }
      int value = 0;
      while (*d >= '0' && *d <= '9' && value <= 1000000) {
        value = value * 10 + (*d++ - '0');
      }
      if (*d == 0) break; // wait for next segment
      if (*d != ';') { p = (char *)d; continue; }
      if (value <= 1000000 && jackpotValues[j] != value) {
        jackpotValues[j] = value;
        changed = true;
        rjUpdates++;
        Serial.printf("[TCP 2112] %s = %d\n", rjNames[j], value);
      }
      p = (char *)d + 1;
    }
  }
  if (changed) {
    Serial.println("========== OLG JACKPOTS ==========");
    for (int j = 0; j < 3; j++) {
      if (jackpotValues[j] >= 0) Serial.printf("%-9s %d\n", rjNames[j], jackpotValues[j]);
      else Serial.printf("%-9s waiting\n", rjNames[j]);
    }
    Serial.println("==================================");
  }
}

void printTCPFlags(uint8_t flags)
{
  if (flags & 0x02) Serial.print("SYN ");
  if (flags & 0x10) Serial.print("ACK ");
  if (flags & 0x08) Serial.print("PSH ");
  if (flags & 0x01) Serial.print("FIN ");
  if (flags & 0x04) Serial.print("RST ");
}

// Ethernet RX callback must not print to Serial or decode frames.
// Queue frame copies and parse them from loop() to avoid blocking Ethernet RX.
struct CapturedFrame { uint8_t *bytes; uint32_t len; };
static QueueHandle_t captureQueue = nullptr;
static volatile uint32_t queueDrops = 0;
static volatile uint32_t allocDrops = 0;
static volatile uint32_t oversizeDrops = 0;
static const uint32_t MAX_CAPTURE_FRAME = 2048;

esp_err_t queueEthernetCallback(esp_eth_handle_t handle, uint8_t *buffer,
                                uint32_t length, void *ctx) {
  if (!buffer) return ESP_OK;
  if (!captureQueue || length == 0 || length > MAX_CAPTURE_FRAME) {
    if (length > MAX_CAPTURE_FRAME) oversizeDrops++;
    free(buffer); return ESP_OK;
  }
  CapturedFrame frame;
  frame.bytes = (uint8_t*)malloc(length);
  frame.len = length;
  if (!frame.bytes) { allocDrops++; free(buffer); return ESP_OK; }
  memcpy(frame.bytes, buffer, length);
  free(buffer);
  if (xQueueSend(captureQueue, &frame, 0) != pdTRUE) {
    queueDrops++;
    free(frame.bytes);
  }
  return ESP_OK;
}

// Passive Ethernet destination-MAC diagnostics (mirrored-port validation).
static uint8_t localMac[6] = {0};
static bool localMacValid = false;
static uint64_t macToLocal = 0, macToOther = 0, macBroadcast = 0, macMulticast = 0;
static uint64_t tcp2112ToLocal = 0, tcp2112ToOther = 0;
static uint64_t tcp2112SynAck = 0, tcp2112Ack = 0, tcp2112FromServer = 0;
static uint8_t lastOtherDest[6] = {0};
static void printMac(const uint8_t *m) {
  for (int i=0;i<6;i++) Serial.printf(i==5 ? "%02X" : "%02X:", m[i]);
}
static bool isLocalDest(const uint8_t *m) {
  return localMacValid && memcmp(m,localMac,6)==0;
}

// V10: passive MAC association diagnostics. These are observations,
// not proof of a router port lock. Never declare a MAC free merely
// because no unicast packets were captured.
static Preferences macStore;
static uint8_t storedMac[6] = {0};
static bool storedMacValid = false;
static uint8_t observedMac[6] = {0};
static bool observedMacValid = false;
static uint32_t observedMacFirstAt = 0;
static uint32_t observedMacLastAt = 0;
static uint32_t observedMacCount = 0;
static uint32_t macChangeCount = 0;
static uint32_t arpFrames = 0;
static uint32_t arpReplyFrames = 0;
static uint32_t lastArpAt = 0;
static uint8_t lastArpSenderMac[6] = {0};
static uint8_t lastArpSenderIP[4] = {0};
static bool lastArpValid = false;
static uint32_t lastPersistAt = 0;
static uint32_t lastPersistCount = 0;
static bool previousMacChanged = false;

static bool validUnicastMac(const uint8_t *m) {
  if (m[0] & 1) return false;
  bool allZero=true;
  for (int i=0;i<6;i++) if(m[i]) allZero=false;
  return !allZero;
}
static void observeTcpDestinationMac(const uint8_t *mac) {
  if (!validUnicastMac(mac)) return;
  if (!observedMacValid || memcmp(observedMac,mac,6)!=0) {
    if (observedMacValid) macChangeCount++;
    memcpy(observedMac,mac,6);
    observedMacValid=true;
    observedMacCount=0;
    observedMacFirstAt=millis();
    previousMacChanged=storedMacValid && memcmp(storedMac,mac,6)!=0;
    Serial.print("[MAC] TCP2112 destination observed: "); printMac(mac); Serial.println();
    if (previousMacChanged) {
      Serial.print("[MAC] CHANGED vs stored MAC: "); printMac(storedMac); Serial.println();
    }
  }
  observedMacCount++;
  observedMacLastAt=millis();
  // Flash storage is written only after repeated observations, never per packet.
  if (observedMacCount >= 3 && (lastPersistCount==0 ||
      (millis()-lastPersistAt > 600000UL && observedMacCount-lastPersistCount>=3))) {
    macStore.putBytes("lastDest", observedMac, 6);
    memcpy(storedMac,observedMac,6);
    storedMacValid=true;
    lastPersistAt=millis();
    lastPersistCount=observedMacCount;
  }
}
static const char* macDiagnosis() {
  if (!observedMacValid) return "AGUARDANDO DIAGNOSTICO";
  if (macChangeCount || previousMacChanged) return "MAC DISPONIVEL - MUDANCA OBSERVADA (NAO GARANTE ACESSO)";
  if (observedMacCount >= 3) return "MAC FIXADO - SUSPEITO (DESTINO REPETIDO)";
  return "AGUARDANDO DIAGNOSTICO";
}
static void printMacDiagnosis() {
  Serial.println("--------- MAC DIAGNOSTIC ---------");
  Serial.printf("MAC STATUS:       %s\n",macDiagnosis());
  Serial.print("TCP2112 DEST:     "); if(observedMacValid) printMac(observedMac); else Serial.print("NONE"); Serial.println();
  Serial.print("STORED DEST:      "); if(storedMacValid) printMac(storedMac); else Serial.print("NONE"); Serial.println();
  Serial.printf("MAC OBSERVATIONS: %lu, changes=%lu\n",(unsigned long)observedMacCount,(unsigned long)macChangeCount);
  Serial.printf("ARP:              %lu frames, %lu replies\n",(unsigned long)arpFrames,(unsigned long)arpReplyFrames);
  if(lastArpValid) {
    Serial.print("LAST ARP SENDER:  "); printMac(lastArpSenderMac);
    Serial.print(" IP: "); printIPBytes(lastArpSenderIP); Serial.println();
  }
  Serial.println("NOTE: Destination MAC alone does not prove router MAC locking.");
  Serial.println("NOTE: No TCP2112 is UNKNOWN, not MAC AVAILABLE.");
  Serial.println("----------------------------------");
}

// ======================================================
// RAW ETHERNET CALLBACK
// ======================================================

esp_err_t rawEthernetCallback(
  esp_eth_handle_t ethHandle,
  uint8_t *buffer,
  uint32_t length,
  void *privateData
)
{
  if (!buffer || length < 14)
  {
    if (buffer)
      free(buffer);

    return ESP_OK;
  }

  const uint8_t *dstMac = buffer;
  bool broadcast = true;
  for (int i=0;i<6;i++) if (dstMac[i]!=0xff) broadcast=false;
  if (broadcast) macBroadcast++;
  else if (dstMac[0] & 1) macMulticast++;
  else if (isLocalDest(dstMac)) macToLocal++;
  else { macToOther++; memcpy(lastOtherDest,dstMac,6); }
  totalFrames++;
  anyTrafficDetected = true;

  uint32_t ethernetHeaderLength = 14;

  uint16_t etherType =
    ((uint16_t)buffer[12] << 8) |
    buffer[13];

  // IEEE 802.1Q VLAN tag
  if ((etherType == 0x8100 || etherType == 0x88A8) && length >= 18)
  {
    etherType =
      ((uint16_t)buffer[16] << 8) |
      buffer[17];

    ethernetHeaderLength = 18;
  }

  if ((etherType == 0x8100 || etherType == 0x88A8) && length >= 22) {
    etherType = ((uint16_t)buffer[20] << 8) | buffer[21];
    ethernetHeaderLength = 22;
  }

  // Passive ARP visibility (Ethernet/IPv4 ARP, including VLAN frames).
  if (etherType == 0x0806 && length >= ethernetHeaderLength + 28) {
    const uint8_t *arp = buffer + ethernetHeaderLength;
    if (arp[0]==0 && arp[1]==1 && arp[2]==8 && arp[3]==0 &&
        arp[4]==6 && arp[5]==4) {
      arpFrames++;
      if (arp[6]==0 && arp[7]==2) arpReplyFrames++;
      memcpy(lastArpSenderMac,arp+8,6);
      memcpy(lastArpSenderIP,arp+14,4);
      lastArpAt=millis(); lastArpValid=true;
    }
    free(buffer); return ESP_OK;
  }

  // IPv4 only
  if (
    etherType != 0x0800 ||
    length < ethernetHeaderLength + 20
  )
  {
    free(buffer);
    return ESP_OK;
  }

  ipv4Frames++;

  uint8_t *ip = buffer + ethernetHeaderLength;
  uint8_t version = ip[0] >> 4;
  uint8_t ipHeaderLength = (ip[0] & 0x0F) * 4;

  if (
    version != 4 ||
    ipHeaderLength < 20 ||
    length < ethernetHeaderLength + ipHeaderLength
  )
  {
    free(buffer);
    return ESP_OK;
  }

  uint16_t ipTotalLength =
    ((uint16_t)ip[2] << 8) |
    ip[3];

  uint8_t protocol = ip[9];
  uint8_t *sourceIP = &ip[12];
  uint8_t *destinationIP = &ip[16];

  if (isCarmanahMulticast(destinationIP))
    multicastDetected = true;

  // ----------------------------------------------------
  // UDP 8001
  // ----------------------------------------------------

  if (protocol == 17)
  {
    uint32_t udpOffset = ethernetHeaderLength + ipHeaderLength;

    if (length >= udpOffset + 8)
    {
      uint16_t sourcePort =
        ((uint16_t)buffer[udpOffset] << 8) |
        buffer[udpOffset + 1];

      uint16_t destinationPort =
        ((uint16_t)buffer[udpOffset + 2] << 8) |
        buffer[udpOffset + 3];

      if (
        sourcePort == CARMANAH_UDP_PORT ||
        destinationPort == CARMANAH_UDP_PORT
      )
      {
        if (!udp8001Detected)
        {
          Serial.println();
          Serial.println("*** UDP 8001 DETECTED ***");
          Serial.print("SOURCE: ");
          printIPBytes(sourceIP);
          Serial.printf(":%u", sourcePort);
          Serial.print(" -> DESTINATION: ");
          printIPBytes(destinationIP);
          Serial.printf(":%u\n", destinationPort);
        }

        udp8001Detected = true;
        udp8001Frames++;
      }
    }

    free(buffer);
    return ESP_OK;
  }

  // ----------------------------------------------------
  // TCP 2112
  // ----------------------------------------------------

  if (protocol != 6)
  {
    free(buffer);
    return ESP_OK;
  }

  uint32_t tcpOffset = ethernetHeaderLength + ipHeaderLength;

  if (length < tcpOffset + 20)
  {
    free(buffer);
    return ESP_OK;
  }

  // Non-initial IPv4 fragments do not contain a TCP header.
  uint16_t fragmentField = ((uint16_t)ip[6] << 8) | ip[7];
  if ((fragmentField & 0x1FFF) != 0) { free(buffer); return ESP_OK; }

  uint8_t *tcp = buffer + tcpOffset;
  allTcpFrames++;
  if (tcp[13] & 0x02) tcpSynFrames++;
  if (tcp[13] & 0x04) tcpRstFrames++;

  uint16_t sourcePort =
    ((uint16_t)tcp[0] << 8) |
    tcp[1];

  uint16_t destinationPort =
    ((uint16_t)tcp[2] << 8) |
    tcp[3];

  if (
    sourcePort != CARMANAH_TCP_PORT &&
    destinationPort != CARMANAH_TCP_PORT
  )
  {
    free(buffer);
    return ESP_OK;
  }

  bool firstTCP2112 = !tcp2112Detected;

  tcp2112Detected = true;
  tcp2112Frames++;
  observeTcpDestinationMac(buffer);
  if (isLocalDest(buffer)) tcp2112ToLocal++;
  else tcp2112ToOther++;
  if (sourcePort == CARMANAH_TCP_PORT) tcp2112FromServer++;
  if ((tcp[13] & 0x12) == 0x12) tcp2112SynAck++;
  if (tcp[13] & 0x10) tcp2112Ack++;
  lastTcp2112At = millis();

  uint8_t tcpFlags = tcp[13];
  uint8_t tcpHeaderLength = ((tcp[12] >> 4) & 0x0F) * 4;

  if (tcpHeaderLength < 20)
    tcpHeaderLength = 20;

  uint32_t payloadOffset = tcpOffset + tcpHeaderLength;
  uint32_t payloadLength = 0;

  if (ipTotalLength >= ipHeaderLength + tcpHeaderLength)
  {
    payloadLength =
      ipTotalLength - ipHeaderLength - tcpHeaderLength;
  }

  uint32_t maximumAvailable = 0;

  if (length > payloadOffset)
    maximumAvailable = length - payloadOffset;

  if (payloadLength > maximumAvailable)
    payloadLength = maximumAvailable;

  bool logThisPacket = firstTCP2112 || tcp2112Frames <= TCP_LOG_LIMIT || (tcp2112Frames % 100 == 0);
  if (logThisPacket) {
  Serial.println();
  Serial.println("========================================");

  if (firstTCP2112)
    Serial.println("*** FIRST TCP 2112 DETECTED ***");
  else
    Serial.println("*** TCP 2112 PACKET ***");

  Serial.print("SOURCE: ");
  printIPBytes(sourceIP);
  Serial.printf(":%u", sourcePort);

  Serial.print(" -> DESTINATION: ");
  printIPBytes(destinationIP);
  Serial.printf(":%u\n", destinationPort);

  Serial.print("FLAGS: ");
  printTCPFlags(tcpFlags);
  Serial.println();

  Serial.printf(
    "PAYLOAD: %lu bytes\n",
    (unsigned long)payloadLength
  );

  } // end header logging

  if (payloadLength > 0)
  {
    uint8_t *payload = buffer + payloadOffset;

    tcp2112PayloadFrames++;
    tcp2112PayloadBytes += payloadLength;
    // Print EVERY TCP 2112 segment with payload, even after TCP_LOG_LIMIT.
    Serial.printf("\n*** TCP 2112 DATA SEGMENT #%llu (%lu bytes) ***\n",
                  tcp2112PayloadFrames, (unsigned long)payloadLength);
    Serial.print("SOURCE: "); printIPBytes(sourceIP);
    Serial.printf(":%u -> ", sourcePort); printIPBytes(destinationIP);
    Serial.printf(":%u\n", destinationPort);
    Serial.print("FLAGS: "); printTCPFlags(tcpFlags); Serial.println();
    printPayloadHEX(payload, payloadLength);
    inspectRJ2112(payload, payloadLength);

    if (containsText(payload, payloadLength, "RJ"))
    {
      rjDetected = true;
      rjFrames++;

      if (logThisPacket) Serial.println("*** RJ JACKPOT DATA CONFIRMED ***");
    }

    if (containsText(payload, payloadLength, "RS"))
    {
      rsDetected = true;

      if (logThisPacket) Serial.println("*** RS RESPONSE CONFIRMED ***");
    }
  }

  if (logThisPacket) Serial.println("========================================");

  free(buffer);
  return ESP_OK;
}

// ======================================================
// START SNIFFER
// ======================================================

void startSniffer()
{
  if (snifferStarted || snifferError)
    return;

  esp_eth_handle_t ethHandle = ETH.handle();

  if (ethHandle == nullptr)
  {
    Serial.println("[ERROR] Ethernet handle is NULL");
    snifferError = true;
    return;
  }

  Serial.println();
  Serial.println("########################################");
  Serial.println(" STARTING CARMANAH NETWORK DETECTOR");
  Serial.println("########################################");

  bool promiscuous = true;

  esp_err_t error = esp_eth_ioctl(
    ethHandle,
    ETH_CMD_S_PROMISCUOUS,
    &promiscuous
  );

  if (error != ESP_OK)
  {
    Serial.printf("[ERROR] Promiscuous mode: %d\n", error);
    snifferError = true;
    return;
  }

  if (!captureQueue) captureQueue = xQueueCreate(64, sizeof(CapturedFrame));
  if (!captureQueue) {
    Serial.println("[ERROR] Unable to create capture queue");
    snifferError = true;
    return;
  }
  error = esp_eth_update_input_path(
    ethHandle,
    queueEthernetCallback,
    nullptr
  );

  if (error != ESP_OK)
  {
    Serial.printf("[ERROR] RAW callback: %d\n", error);
    snifferError = true;
    return;
  }

  snifferStarted = true;
  snifferStartedAt = millis();

  uint8_t mac[6] = {0};
  if (esp_eth_ioctl(ethHandle, ETH_CMD_G_MAC_ADDR, mac) == ESP_OK) {
    memcpy(localMac,mac,6); localMacValid=true;
    Serial.print("[MAC] Local interface: "); printMac(localMac); Serial.println();
  } else Serial.println("[WARN] Unable to read local MAC");
  Serial.println("[OK] Promiscuous mode requested successfully");
  Serial.println("[OK] RAW capture active");
  Serial.println("[OK] Monitoring UDP 8001");
  Serial.println("[OK] Monitoring multicast 239.192.1.x");
  Serial.println("[OK] Monitoring TCP 2112");
  Serial.println("[OK] Passive MAC association and ARP monitor V10");
  Serial.println("[OK] TCP 2112 RJone/RJtwo/RJthree decoder active");
  Serial.println("[LED] BLUE = monitoring");
  Serial.println("[LED] GREEN = TCP 2112 detected");
  Serial.println("########################################");
}

// ======================================================
// NETWORK EVENTS
// ======================================================

void onNetworkEvent(arduino_event_id_t event)
{
  switch (event)
  {
    case ARDUINO_EVENT_ETH_START:
      Serial.println("[ETH] STARTED");
      ETH.setHostname("carmanah-port-detector");
      break;

    case ARDUINO_EVENT_ETH_CONNECTED:
      ethConnected = true;
      linkUpAt = millis();
      Serial.println("[ETH] LINK UP");
      Serial.println("[ETH] Waiting for DHCP...");
      break;

    case ARDUINO_EVENT_ETH_GOT_IP:
      gotIP = true;
      dhcpSucceeded = true;
      gotIpAt = millis();

      Serial.println();
      Serial.println("[ETH] DHCP SUCCESS");
      Serial.print("IP:       ");
      Serial.println(ETH.localIP());
      Serial.print("MASK:     ");
      Serial.println(ETH.subnetMask());
      Serial.print("GATEWAY:  ");
      Serial.println(ETH.gatewayIP());
      Serial.print("MAC:      ");
      Serial.println(ETH.macAddress());
      Serial.print("SPEED:    ");
      Serial.print(ETH.linkSpeed());
      Serial.println(" Mbps");
      Serial.println("[ETH] Capture starts in 2 seconds...");
      break;

    case ARDUINO_EVENT_ETH_LOST_IP:
      gotIP = false;
      Serial.println("[ETH] IP LOST");
      break;

    case ARDUINO_EVENT_ETH_DISCONNECTED:
      ethConnected = false;
      gotIP = false;
      Serial.println("[ETH] LINK DOWN");
      break;

    default:
      break;
  }
}

// ======================================================
// SERIAL SUMMARY
// ======================================================

void printStatus()
{
  Serial.println();
  Serial.println("------------- STATUS -------------");
  Serial.printf("LINK:             %s\n", ethConnected ? "YES" : "NO");
  Serial.printf("DHCP:             %s\n", dhcpSucceeded ? "YES" : "NO");
  Serial.printf("RAW CAPTURE:      %s\n", snifferStarted ? "YES" : "NO");
  Serial.printf("TOTAL FRAMES:     %llu\n", totalFrames);
  Serial.printf("IPv4 FRAMES:      %llu\n", ipv4Frames);
  Serial.printf("UDP 8001:         %s (%llu)\n", udp8001Detected ? "YES" : "NO", udp8001Frames);
  Serial.printf("239.192.1.x:      %s\n", multicastDetected ? "YES" : "NO");
  Serial.printf("TCP ALL:          %llu (SYN:%llu RST:%llu)\n", allTcpFrames, tcpSynFrames, tcpRstFrames);
  Serial.printf("TCP 2112:         %s (%llu)\n", tcp2112Detected ? "YES" : "NO", tcp2112Frames);
  if (tcp2112Detected) Serial.printf("LAST TCP 2112:    %lu seconds ago\n", (unsigned long)((millis() - lastTcp2112At) / 1000));
  if (snifferStarted) Serial.printf("CAPTURE TIME:     %lu seconds\n", (unsigned long)((millis() - snifferStartedAt) / 1000));
  Serial.printf("CAPTURE DROPS:    queue=%lu alloc=%lu oversize=%lu\n",
                (unsigned long)queueDrops, (unsigned long)allocDrops,
                (unsigned long)oversizeDrops);
  Serial.printf("DEST MAC COUNTS:  local=%llu other=%llu multicast=%llu broadcast=%llu\n",
                macToLocal,macToOther,macMulticast,macBroadcast);
  Serial.print("LOCAL MAC:        "); if(localMacValid) printMac(localMac); else Serial.print("UNKNOWN"); Serial.println();
  Serial.print("LAST OTHER DEST:  "); if(macToOther) printMac(lastOtherDest); else Serial.print("NONE"); Serial.println();
  Serial.printf("TCP2112 DEST MAC: local=%llu other=%llu\n",tcp2112ToLocal,tcp2112ToOther);
  Serial.printf("TCP2112 REPLIES:  server-src=%llu SYN-ACK=%llu ACK=%llu\n",
                tcp2112FromServer,tcp2112SynAck,tcp2112Ack);
  Serial.printf("TCP 2112 DATA:    %llu packets, %llu bytes\n",
                tcp2112PayloadFrames, tcp2112PayloadBytes);
  Serial.printf("RJ DATA:          %s (%llu)\n", rjDetected ? "YES" : "NO", rjFrames);
  Serial.printf("RJ VALUES:        %d / %d / %d (one/two/three)\n", jackpotValues[0], jackpotValues[1], jackpotValues[2]);
  Serial.printf("RS RESPONSE:      %s\n", rsDetected ? "YES" : "NO");
  Serial.println("----------------------------------");
  printMacDiagnosis();
}

// ======================================================
// UNIT LCD - TCP 2112 / RJ / MAC STATUS (landscape 240x135)
// ======================================================
static void lcdLine(int y, const char* msg, uint16_t color, int size=1) {
  unitLCD.setTextSize(size);
  unitLCD.setTextColor(color, TFT_BLACK);
  unitLCD.setCursor(6,y);
  unitLCD.print(msg);
}

static void lcdDrawStatus() {
  if (!lcdReady || millis() - lastLcdDraw < 1200) return;
  lastLcdDraw = millis();
  const uint32_t now=millis();
  const bool recentTcp=tcp2112Detected && (now-lastTcp2112At < TEST_TIMEOUT_MS);
  const bool hasRJ = jackpotValues[0]>=0 || jackpotValues[1]>=0 || jackpotValues[2]>=0;
  const bool timeoutReached = snifferStarted && (now - snifferStartedAt >= TEST_TIMEOUT_MS);
  const bool carmanahTraffic = udp8001Detected || multicastDetected;
  const char* tcpLabel = !ethConnected ? "ETHERNET OFF" :
      !snifferStarted ? "STARTING..." :
      (recentTcp && hasRJ) ? "TCP 2112: NUMBERS" :
      recentTcp ? (tcp2112PayloadBytes == 0 ? "TCP 2112: SYN ONLY" : "TCP 2112: DATA") :
      !timeoutReached ? "TCP 2112: WAIT" :
      carmanahTraffic ? "DOTS - NO TCP 2112" : "NO CARMANAH TRAFFIC";
  const uint16_t tcpColor = !ethConnected ? TFT_RED :
      (recentTcp && hasRJ) ? TFT_GREEN :
      timeoutReached && !recentTcp ? TFT_RED : TFT_YELLOW;
  // Two pages rotate every 7 seconds. Page 0 prioritizes jackpots.
  const bool macPage = ((now/7000UL)%2UL)==1UL;
  unitLCD.fillScreen(TFT_BLACK);
  unitLCD.fillRect(0,0,240,23,0x1082);
  lcdLine(5,macPage ? "CARMANAH / MAC" : "CARMANAH / JACKPOTS",TFT_WHITE,2);
  if (!macPage) {
    lcdLine(30,tcpLabel,tcpColor,1);

    char value[28];
    const char* labels[3]={"RJone","RJtwo","RJthree"};
    for(int i=0;i<3;i++) {
      const int x=5+i*80;
      unitLCD.drawRoundRect(x,61,75,58,5,0x8410);
      unitLCD.setTextSize(1);
      unitLCD.setTextColor(0xC618,TFT_BLACK);
      unitLCD.setCursor(x+7,67); unitLCD.print(labels[i]);
      snprintf(value,sizeof(value),"%d",jackpotValues[i]);
      unitLCD.setTextSize(3);
      unitLCD.setTextColor(jackpotValues[i]>=0 ? TFT_WHITE : 0x8410,TFT_BLACK);
      unitLCD.setCursor(x+7,84);
      unitLCD.print(jackpotValues[i]>=0 ? value : "--");
    }
    if (!hasRJ) lcdLine(124,"RJ DATA NOT CAPTURED",0x8410,1);
    else lcdLine(124,"RJ VALUES: LAST SEEN",TFT_GREEN,1);
  } else {
    lcdLine(29,tcpLabel,tcpColor,1);
    const bool changed = macChangeCount || previousMacChanged;
    if (changed) lcdLine(55,"MAC CHANGED",TFT_CYAN,2);
    else if (observedMacValid && observedMacCount>=3) lcdLine(55,"MAC FIXED?",TFT_YELLOW,2);
    else lcdLine(55,"MAC UNKNOWN",TFT_WHITE,2);
    char macText[32];
    if(observedMacValid) {
      snprintf(macText,sizeof(macText),"%02X:%02X:%02X:%02X:%02X:%02X",observedMac[0],observedMac[1],observedMac[2],observedMac[3],observedMac[4],observedMac[5]);
    } else snprintf(macText,sizeof(macText),"NO MAC OBSERVED");
    lcdLine(84,macText,TFT_WHITE,2);
    lcdLine(116,changed ? "CHANGE OBSERVED" : "SAME MAC IS NOT PROOF",0x8410,1);
  }
}

// ======================================================
// LED DIAGNOSTIC ENGINE
// ======================================================

void updateDiagnosticLED()
{
  static unsigned long lastSlowBlink = 0;
  static unsigned long lastFastBlink = 0;
  static bool slowBlinkState = false;
  static bool fastBlinkState = false;

  unsigned long now = millis();

  if (now - lastSlowBlink >= 500)
  {
    lastSlowBlink = now;
    slowBlinkState = !slowBlinkState;
  }

  if (now - lastFastBlink >= 150)
  {
    lastFastBlink = now;
    fastBlinkState = !fastBlinkState;
  }

  // Highest priority: internal capture error
  if (snifferError)
  {
    ledRed();
    return;
  }

  // MAC status is available via Serial Monitor; LEDs keep V9 network
  // diagnostics to avoid mistaking a suspected MAC lock for a proven fault.
  // Strongest confirmation: RJ payload recently found (historical flag).
  if (rjDetected && tcp2112Detected && millis() - lastTcp2112At < TEST_TIMEOUT_MS)
  {
    if (fastBlinkState)
      ledGreen();
    else
      ledOff();

    return;
  }

  // V10: show passive MAC assessment without laptop.
  // Cyan = destination MAC changed (evidence of reassociation).
  // Alternating red/green = repeated SYN to one MAC (suspected fixation only).
  // Green = TCP2112 observed but insufficient MAC evidence.
  if (tcp2112Detected && millis() - lastTcp2112At < TEST_TIMEOUT_MS)
  {
    if (macChangeCount || previousMacChanged) ledCyan();
    else if (observedMacCount >= 3) {
      if (slowBlinkState) ledRed(); else ledGreen();
    } else ledGreen();
    return;
  }

  // Five-minute silence is evaluated independently of DHCP.
  if (snifferStarted && millis() - snifferStartedAt >= TEST_TIMEOUT_MS)
  {
    if (udp8001Detected || multicastDetected)
    {
      ledPurple();
      return;
    }
    if (slowBlinkState) ledWhite(); else ledOff();
    return;
  }

  // While monitoring, purple blinking means UDP 8001 was seen
  // but TCP 2112 has not appeared yet.
  if (snifferStarted && (udp8001Detected || multicastDetected))
  {
    if (slowBlinkState)
      ledPurple();
    else
      ledBlue();

    return;
  }

  // Normal monitoring
  if (snifferStarted)
  {
    ledBlue();
    return;
  }

  // Ethernet link active, waiting for DHCP
  if (ethConnected)
  {
    if (slowBlinkState)
      ledYellow();
    else
      ledOff();

    return;
  }

  // No Ethernet link
  if (slowBlinkState)
    ledRed();
  else
    ledOff();
}

// ======================================================
// SETUP
// ======================================================

void setup()
{
  Serial.begin(115200);
  delay(2000);

  pinMode(LED_RED_PIN, OUTPUT);
  pinMode(LED_GREEN_PIN, OUTPUT);
  pinMode(LED_BLUE_PIN, OUTPUT);

  ledOff();

  // The PoE-P4 Grove connector is PORT.CUSTOM, not the usual PORT.A pins.
  // LCD communicates via I2C, not direct SPI/ST7789 pins.
  lcdReady = unitLCD.init(LCD_SDA_PIN, LCD_SCL_PIN, 400000);
  if (lcdReady) {
    unitLCD.setRotation(1);  // 240x135 landscape
    unitLCD.fillScreen(TFT_BLACK);
    unitLCD.setTextColor(TFT_WHITE);
    unitLCD.setTextSize(2);
    unitLCD.setCursor(12,45);
    unitLCD.print("CARMANAH V12");
    Serial.println("[LCD] Unit LCD detected on GPIO53/54");
  } else {
    Serial.println("[LCD] NOT FOUND - check Grove cable and GPIO53/54");
  }

  Serial.println();
  Serial.println("========================================");
  Serial.println(" CARMANAH TCP 2112 RJ DECODER V11");
  Serial.println(" M5STACK UNIT PoE-P4");
  Serial.println("========================================");
  Serial.println("RED BLINK   = NO ETHERNET LINK");
  Serial.println("YELLOW      = WAITING FOR DHCP");
  Serial.println("BLUE        = MONITORING");
  Serial.println("PURPLE      = UDP/MULTICAST, NO RECENT TCP 2112 AFTER 5 MIN");
  Serial.println("GREEN       = TCP 2112 SEEN IN LAST 5 MIN");
  Serial.println("GREEN BLINK = RJ DATA DETECTED");
  Serial.println("CYAN = TCP2112 DEST MAC CHANGED (REASSOCIATION OBSERVED)");
  Serial.println("RED/GREEN ALTERNATING = SAME MAC REPEATED (SUSPECTED ONLY)");
  Serial.println("MAC STATUS = AVAILABLE / SUSPECTED FIXED / UNKNOWN (SERIAL)");
  Serial.println("WHITE BLINK = NO CARMANAH TRAFFIC AFTER 5 MIN");
  Serial.println("DHCP NO IS NOT A FAULT ON MIRROR PORT");
  Serial.println("SYN ONLY / 0 BYTE PAYLOAD = NO JACKPOT DATA DECODED");
  Serial.println("========================================");

  macStore.begin("carmanah-mac", false);
  if (macStore.getBytesLength("lastDest") == 6) {
    macStore.getBytes("lastDest", storedMac, 6);
    storedMacValid = validUnicastMac(storedMac);
  }
  Serial.print("[MAC] Previous stored TCP2112 destination: ");
  if(storedMacValid) printMac(storedMac); else Serial.print("NONE");
  Serial.println();
  Network.onEvent(onNetworkEvent);

  ETH.begin(
    ETH_PHY_TYPE,
    ETH_PHY_ADDR,
    ETH_PHY_MDC,
    ETH_PHY_MDIO,
    ETH_PHY_POWER,
    ETH_CLK_MODE
  );
}

// ======================================================
// LOOP
// ======================================================

void loop()
{
  static unsigned long lastStatusAt = 0;
  // Drain captured frames outside the Ethernet driver callback.
  CapturedFrame frame;
  uint8_t processed = 0;
  while (captureQueue && processed < 64 &&
         xQueueReceive(captureQueue, &frame, 0) == pdTRUE) {
    rawEthernetCallback(ETH.handle(), frame.bytes, frame.len, nullptr);
    processed++;
  }

  // Start capture two seconds after successful DHCP.
  if (
    gotIP &&
    !snifferStarted &&
    !snifferError &&
    millis() - gotIpAt >= START_AFTER_IP_MS
  )
  {
    startSniffer();
  }

  // Mirror destination ports may never receive DHCP; capture anyway.
  if (
    ethConnected &&
    !dhcpSucceeded &&
    !snifferStarted &&
    !snifferError &&
    millis() - linkUpAt >= DHCP_TIMEOUT_MS
  )
  {
    Serial.println();
    Serial.println("[WARNING] DHCP FAILED AFTER 30 SECONDS");
    Serial.println("[WARNING] Starting passive RAW capture");
    startSniffer();
  }

  // First five-minute diagnosis; monitoring continues indefinitely.
  if (
    snifferStarted &&
    !testTimedOut &&
    millis() - snifferStartedAt >= TEST_TIMEOUT_MS
  )
  {
    testTimedOut = true;
  }

  if (testTimedOut && !timeoutMessagePrinted)
  {
    timeoutMessagePrinted = true;

    Serial.println();
    Serial.println("########################################");
    Serial.println(" FINAL DIAGNOSIS");

    if (tcp2112Detected && millis() - lastTcp2112At < TEST_TIMEOUT_MS)
      Serial.println("RESULT: TCP 2112 OBSERVED - CHECK RJ / DISPLAY");
    else if (udp8001Detected || multicastDetected)
      Serial.println("RESULT: DOTS PATTERN - UDP/MULTICAST PRESENT, TCP 2112 NOT RECENTLY OBSERVED");
    else
      Serial.println("RESULT: NO RECENT TCP 2112 AND NO CARMANAH UDP/MULTICAST");
    Serial.println("NOTE: DHCP NO IS NORMAL ON A MIRROR-ONLY PORT");
    Serial.println("NOTE: ABSENCE OF TCP 2112 IS NOT PROOF OF ROUTER BLOCKING");

    Serial.println("########################################");
    printStatus();
  }

  if (
    snifferStarted &&
    millis() - lastStatusAt >= STATUS_INTERVAL_MS
  )
  {
    lastStatusAt = millis();
    printStatus();
  }

  updateDiagnosticLED();
  lcdDrawStatus();
  delay(10);
}