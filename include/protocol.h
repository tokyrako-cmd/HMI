#pragma once

#include <Arduino.h>

/* ============================================================
   TYPES TEXTE EXISTANTS
   ============================================================ */

enum ProtocolMessageType
{
  MSG_UNKNOWN = 0,
  MSG_CMD,
  MSG_SET,
  MSG_DATA,
  MSG_ACK,
  MSG_NACK,
  MSG_ALARM,
  MSG_FAULT,
  MSG_DBG
};

typedef void (*ProtocolCallback)(
  ProtocolMessageType type,
  const String& key,
  const String& value
);

/* ============================================================
   FRAME BINAIRE 32 BITS
   ============================================================ */

static const uint8_t FRAME_START_BYTE = 0xAA;
static const uint8_t FRAME_END_BYTE   = 0x55;

struct BinaryFrame
{
  uint8_t command;
  uint8_t process;
  uint8_t faults;
  uint8_t outputs;
};

struct FrameRxResult
{
  bool valid;
  bool badFrame;
  BinaryFrame frame;
};

extern uint32_t protocolGoodFrameCount;
extern uint32_t protocolBadFrameCount;

/* ============================================================
   API TEXTE EXISTANTE
   ============================================================ */

void protocolInit(Stream& serialPort);
void protocolSetCallback(ProtocolCallback callback);
void protocolLoop();

void protocolSendCmd(const String& key, const String& value = "");
void protocolSendSet(const String& key, const String& value = "");
void protocolSendData(const String& key, const String& value = "");
void protocolSendAck(const String& key, const String& value = "");
void protocolSendNack(const String& key, const String& value = "");
void protocolSendAlarm(const String& value);
void protocolSendFault(const String& value);
void protocolSendDebug(const String& value);

/* ============================================================
   API BINAIRE AJOUTEE
   ============================================================ */

uint8_t protocolComputeCrc(const BinaryFrame& frame);

void protocolSendFrame(const BinaryFrame& frame);
FrameRxResult protocolReceiveFrame();

uint32_t protocolPack32(const BinaryFrame& frame);
BinaryFrame protocolUnpack32(uint32_t raw);