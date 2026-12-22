// BLE GATT server implementing PROTOCOL.md v1.
#pragma once
#include <Arduino.h>

struct BleCommand {
  uint8_t len;
  uint8_t data[8];
};

void bleBegin();
const char *bleName();

bool bleConnected();
bool bleOrientSubscribed();
bool bleLogSubscribed();

// Events from the BLE task, consumed by loop(). Each returns true once per event.
bool blePopConnected();
bool blePopDisconnected();
bool blePopCommand(BleCommand &c);

void bleSendOrientation(const float q[4], uint8_t face);           // 9 B notify
void bleSetState(const uint8_t s[8], bool notify);                  // 8 B read/notify
bool bleSendLog(const uint8_t e[13]);                               // 13 B notify
