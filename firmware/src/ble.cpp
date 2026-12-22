#include "ble.h"
#include <NimBLEDevice.h>
#include <esp_mac.h>

#define SERVICE_UUID     "0c1cce0b-ae88-4735-aa84-f82a52c96840"
#define ORIENT_UUID      "df647422-2b32-4a07-b61b-b6cdeb6f0a97"
#define STATE_UUID       "ecb4eaf7-2901-4766-987b-368b068e16b3"
#define LOG_UUID         "87439c44-e5dd-44ee-ab5d-5dd67bcc59d0"
#define COMMAND_UUID     "d75dc4f4-a849-4390-b025-85669006b271"

static char devName[16] = "Cubie-0000";
static NimBLEServer *server = nullptr;
static NimBLECharacteristic *chOrient = nullptr, *chState = nullptr, *chLog = nullptr, *chCmd = nullptr;

static volatile bool connected = false, orientSub = false, logSub = false;
static volatile bool evConnected = false, evDisconnected = false;
static QueueHandle_t cmdQueue = nullptr;

class ServerCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *s, NimBLEConnInfo &info) override {
    connected = true;
    evConnected = true;
    // Ask for a 15-30 ms interval so 30 Hz orientation flows smoothly.
    s->updateConnParams(info.getConnHandle(), 12, 24, 0, 400);
  }
  void onDisconnect(NimBLEServer *s, NimBLEConnInfo &info, int reason) override {
    connected = false;
    orientSub = false;
    logSub = false;
    evDisconnected = true;
    NimBLEDevice::startAdvertising();
  }
};

class CharCB : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic *c, NimBLEConnInfo &info, uint16_t subValue) override {
    bool on = subValue & 0x0001;   // notifications bit
    if (c == chOrient) orientSub = on;
    else if (c == chLog) logSub = on;
  }
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &info) override {
    if (c != chCmd || !cmdQueue) return;
    NimBLEAttValue v = c->getValue();
    BleCommand cmd = {};
    cmd.len = v.size() > sizeof(cmd.data) ? sizeof(cmd.data) : v.size();
    memcpy(cmd.data, v.data(), cmd.len);
    xQueueSend(cmdQueue, &cmd, 0);
  }
};

static ServerCB serverCB;
static CharCB charCB;

void bleBegin() {
  cmdQueue = xQueueCreate(16, sizeof(BleCommand));

  // Name from the last 2 bytes of the BLE MAC (as printed, AA:BB:CC:DD:EE:FF -> EEFF)
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_BT);
  snprintf(devName, sizeof(devName), "Cubie-%02X%02X", mac[4], mac[5]);

  NimBLEDevice::init(devName);
  server = NimBLEDevice::createServer();
  server->setCallbacks(&serverCB);

  NimBLEService *svc = server->createService(SERVICE_UUID);
  chOrient = svc->createCharacteristic(ORIENT_UUID, NIMBLE_PROPERTY::NOTIFY);
  chState  = svc->createCharacteristic(STATE_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  chLog    = svc->createCharacteristic(LOG_UUID, NIMBLE_PROPERTY::NOTIFY);
  chCmd    = svc->createCharacteristic(COMMAND_UUID, NIMBLE_PROPERTY::WRITE);
  chOrient->setCallbacks(&charCB);
  chLog->setCallbacks(&charCB);
  chCmd->setCallbacks(&charCB);

  uint8_t initState[8] = {255, 255, 0, 0, 0, 0, 0, 0};
  chState->setValue(initState, sizeof(initState));
  // (services start with the server, which advertising start() brings up)

  // 31-byte advert: flags + full name; the 128-bit service UUID goes in the scan response.
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  NimBLEAdvertisementData advData, scanData;
  advData.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
  advData.setName(devName);
  scanData.setCompleteServices(NimBLEUUID(SERVICE_UUID));
  adv->setAdvertisementData(advData);
  adv->enableScanResponse(true);
  adv->setScanResponseData(scanData);
  adv->start();

  Serial.printf("[ble] advertising as %s\n", devName);
}

const char *bleName() { return devName; }
bool bleConnected() { return connected; }
bool bleOrientSubscribed() { return connected && orientSub; }
bool bleLogSubscribed() { return connected && logSub; }

bool blePopConnected() { if (!evConnected) return false; evConnected = false; return true; }
bool blePopDisconnected() { if (!evDisconnected) return false; evDisconnected = false; return true; }
bool blePopCommand(BleCommand &c) { return cmdQueue && xQueueReceive(cmdQueue, &c, 0) == pdTRUE; }

static void put16(uint8_t *p, int16_t v) { p[0] = (uint16_t)v; p[1] = (uint16_t)v >> 8; }

void bleSendOrientation(const float q[4], uint8_t face) {
  if (!bleOrientSubscribed()) return;
  uint8_t b[9];
  for (int i = 0; i < 4; i++) {
    float v = q[i];
    if (v > 1) v = 1; else if (v < -1) v = -1;
    put16(b + i * 2, (int16_t)lroundf(v * 32767.0f));
  }
  b[8] = face;
  chOrient->notify(b, sizeof(b));
}

void bleSetState(const uint8_t s[8], bool notify) {
  chState->setValue(s, 8);
  if (notify && connected) chState->notify();
}

bool bleSendLog(const uint8_t e[13]) {
  if (!bleLogSubscribed()) return false;
  return chLog->notify(e, 13);
}
