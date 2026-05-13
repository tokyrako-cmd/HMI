#include "protocol.h"

/* ================================
   VARIABLES INTERNES
   ================================ */

static Stream* protoSerial = nullptr;

static String rxBuffer = "";

static ProtocolCallback rxCallback = nullptr;

/* ================================
   CONVERSION TYPE MESSAGE
   ================================ */

static ProtocolMessageType parseType(const String& type)
{
  if (type == "CMD")   return MSG_CMD;
  if (type == "SET")   return MSG_SET;
  if (type == "DATA")  return MSG_DATA;
  if (type == "ACK")   return MSG_ACK;
  if (type == "NACK")  return MSG_NACK;
  if (type == "ALARM") return MSG_ALARM;
  if (type == "FAULT") return MSG_FAULT;
  if (type == "DBG")   return MSG_DBG;

  return MSG_UNKNOWN;
}

/* ================================
   ENVOI LIGNE COMPLETE
   ================================ */

static void protocolSendLine(const String& line)
{
  if (protoSerial == nullptr) return;

  protoSerial->println(line);
}

/* ================================
   ENVOI KEY / VALUE
   ================================ */

static void protocolSendKeyValue(
  const String& type,
  const String& key,
  const String& value
)
{
  if (value.length() > 0)
  {
    protocolSendLine(type + ":" + key + "=" + value);
  }
  else
  {
    protocolSendLine(type + ":" + key);
  }
}

/* ================================
   PARSING D'UNE LIGNE
   ================================ */

static void parseLine(String line)
{
  line.trim();

  if (line.length() == 0) return;

  int sepType = line.indexOf(':');

  if (sepType < 0) return;

  String typeStr = line.substring(0, sepType);

  String payload = line.substring(sepType + 1);

  ProtocolMessageType type = parseType(typeStr);

  if (type == MSG_UNKNOWN) return;

  String key = "";
  String value = "";

  int sepValue = payload.indexOf('=');

  if (sepValue >= 0)
  {
    key = payload.substring(0, sepValue);
    value = payload.substring(sepValue + 1);
  }
  else
  {
    key = payload;
    value = "";
  }

  key.trim();
  value.trim();

  //debug emission HPU
  Serial.print("[HPU RX] ");
Serial.print(typeStr);
Serial.print(" | ");
Serial.print(key);
Serial.print(" = ");
Serial.println(value);
//------------------
  if (rxCallback != nullptr)
  {
    rxCallback(type, key, value);
  }
}

/* ================================
   INITIALISATION
   ================================ */

void protocolInit(Stream& serialPort)
{
  protoSerial = &serialPort;

  rxBuffer = "";

  rxBuffer.reserve(128);
}

/* ================================
   CALLBACK
   ================================ */

void protocolSetCallback(
  ProtocolCallback callback
)
{
  rxCallback = callback;
}

/* ================================
   BOUCLE RECEPTION
   ================================ */

void protocolLoop()
{
  if (protoSerial == nullptr) return;

  while (protoSerial->available())
  {
    char c = protoSerial->read();

    if (c == '\n')
    {
      parseLine(rxBuffer);

      rxBuffer = "";
    }
    else if (c != '\r')
    {
      rxBuffer += c;

      if (rxBuffer.length() > 120)
      {
        rxBuffer = "";
      }
    }
  }
}

/* ================================
   FONCTIONS D'ENVOI
   ================================ */

void protocolSendCmd(
  const String& key,
  const String& value
)
{
  protocolSendKeyValue("CMD", key, value);
}

void protocolSendSet(
  const String& key,
  const String& value
)
{
  protocolSendKeyValue("SET", key, value);
}

void protocolSendData(
  const String& key,
  const String& value
)
{
  protocolSendKeyValue("DATA", key, value);
}

void protocolSendAck(
  const String& key,
  const String& value
)
{
  protocolSendKeyValue("ACK", key, value);
}

void protocolSendNack(
  const String& key,
  const String& value
)
{
  protocolSendKeyValue("NACK", key, value);
}

void protocolSendAlarm(
  const String& value
)
{
  protocolSendLine("ALARM:" + value);
}

void protocolSendFault(
  const String& value
)
{
  protocolSendLine("FAULT:" + value);
}

void protocolSendDebug(
  const String& value
)
{
  protocolSendLine("DBG:" + value);
}