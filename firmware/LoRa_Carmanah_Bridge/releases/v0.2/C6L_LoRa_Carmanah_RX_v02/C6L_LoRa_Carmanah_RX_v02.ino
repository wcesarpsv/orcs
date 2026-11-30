#include <RadioLib.h>
#include <M5Unified.h>
#include <WiFi.h>
#include "esp_ieee802154.h"
#include "BenchProtocol.h"
#include "DirectRadioFrame.h"
SX1262 radio = new Module(23, 7, RADIOLIB_NC, 19);
volatile bool received=false, busy=false, rearm=false;
volatile int outcome=0, txError=0;
bool ready=false, valid=false, fault=false;
uint8_t frame[128]={}, sequence=1;
unsigned values[3]={}, snapshot[3]={};
unsigned long packets=0, lastRx=0, lastRound=0, lastTx=0, lastDisplay=0;
uint8_t indexRJ=3;
float rssi=0;
const char* ids[]={"one","two","three"};
void setFlag(){received=true;}
void IRAM_ATTR esp_ieee802154_transmit_done(const uint8_t *f,const uint8_t *ack,esp_ieee802154_frame_info_t *info){if(ack) esp_ieee802154_receive_handle_done(ack); outcome=1; busy=false; rearm=true;}
void IRAM_ATTR esp_ieee802154_transmit_failed(const uint8_t *f,esp_ieee802154_tx_error_t e){txError=int(e);outcome=-1;busy=false;rearm=true;}
void IRAM_ATTR esp_ieee802154_receive_done(uint8_t *f,esp_ieee802154_frame_info_t *info){esp_ieee802154_receive_handle_done(f);rearm=true;}
void displayStatus(){M5.Display.clear();M5.Display.setCursor(0,0);M5.Display.printf("RX:%lu %.0fdBm\n",packets,rssi);M5.Display.printf("RJ:%u/%u/%u\n",values[0],values[1],values[2]);M5.Display.println(fault?"RADIO FAULT":!ready?"RADIO ERROR":!valid?"WAIT/STALE":"CH12 PAN3332");}
void setup(){Serial.begin(115200);M5.begin();M5.Display.setTextSize(1);auto& ioe=M5.getIOExpander(0);ioe.digitalWrite(7,false);delay(100);ioe.digitalWrite(7,true);ioe.digitalWrite(6,true);ioe.digitalWrite(5,true);int state=radio.begin(915.0,125.0,7,5,0x12,10,8,3.0,true);if(state!=RADIOLIB_ERR_NONE){Serial.printf("LoRa INIT ERROR %d\n",state);return;}radio.setCRC(2);radio.setPacketReceivedAction(setFlag);state=radio.startReceive();if(state!=RADIOLIB_ERR_NONE){Serial.printf("LoRa RX ERROR %d\n",state);return;}Serial.println("LoRa RX OK");WiFi.mode(WIFI_OFF);delay(250);esp_err_t e=esp_ieee802154_enable();if(e!=ESP_OK){Serial.printf("802154 enable error %d\n",int(e));return;}esp_ieee802154_set_promiscuous(true);esp_ieee802154_set_rx_when_idle(true);esp_ieee802154_set_channel(12);esp_ieee802154_set_panid(0x3332);esp_ieee802154_set_short_address(0x0001);e=esp_ieee802154_receive();ready=e==ESP_OK;Serial.printf("Carmanah radio init: %d\n",int(e));displayStatus();}
void loop(){M5.update();unsigned long now=millis();if(received){received=false;String data;int s=radio.readData(data);if(s==RADIOLIB_ERR_NONE){long a,b,c;unsigned long seq;int n=0;if(sscanf(data.c_str(),"RJone=%ld;RJtwo=%ld;RJthree=%ld;SEQ=%lu%n",&a,&b,&c,&seq,&n)==4 && n==data.length() && a>=1&&a<=200&&b>=1&&b<=200&&c>=0&&c<=200){bool changed=!valid||a!=values[0]||b!=values[1]||c!=values[2];values[0]=a;values[1]=b;values[2]=c;lastRx=now;valid=true;packets++;rssi=radio.getRSSI();Serial.printf("LoRa RX #%lu: %ld/%ld/%ld RSSI %.1f\n",packets,a,b,c,rssi);if(changed)lastRound=now-5000UL;}else Serial.println("Invalid LoRa payload");}radio.startReceive();}
if(valid&&now-lastRx>90000UL){valid=false;indexRJ=3;Serial.println("STALE: Carmanah TX stopped");}
if(outcome){int result=outcome;outcome=0;Serial.printf("Carmanah local TX result=%d error=%d\n",result,txError);}
if(busy&&now-lastTx>3000UL){fault=true;Serial.println("Carmanah TX timeout: restart required");}
if(ready&&!fault&&!busy&&rearm){rearm=false;esp_ieee802154_receive();}
if(ready&&!fault&&valid&&!busy){if(indexRJ>=3&&now-lastRound>=5000UL){memcpy(snapshot,values,sizeof(values));indexRJ=0;lastRound=now;}if(indexRJ<3&&now-lastTx>=1500UL){char msg[48];uint8_t i=indexRJ++;if(benchBuildRJ(ids[i],snapshot[i],msg,sizeof(msg))&&buildDirectRadioFrame(msg,sequence++,frame,sizeof(frame))){busy=true;lastTx=now;txError=0;esp_err_t e=esp_ieee802154_transmit(frame,true);Serial.printf("Carmanah TX %s start=%d\n",msg,int(e));if(e!=ESP_OK){busy=false;rearm=true;}}}}
if(now-lastDisplay>=1000UL){lastDisplay=now;displayStatus();}delay(5);}
