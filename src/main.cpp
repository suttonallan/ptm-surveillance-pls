// PTM - Test de la carte LilyGO T-SIM7080G-S3
// 1) allume le modem, 2) lit la SIM, 3) cherche le reseau LTE-M,
// 4) lit le capteur SHT40 s'il est branche (SDA=IO21, SCL=IO47).
// Rien n'est ecrit dans la memoire de la carte.

#include <Arduino.h>
#include <Wire.h>
#define XPOWERS_CHIP_AXP2101
#include "XPowersLib.h"

// Broches internes de la carte (schema LilyGO)
#define PMU_SDA 15
#define PMU_SCL 7
#define MODEM_PWR 41
#define MODEM_RXD 4
#define MODEM_TXD 5

// Capteur SHT40 (fils soudes)
#define SHT_SDA 21
#define SHT_SCL 47
#define SHT_ADDR 0x44

// Point d'acces Telnyx
const char *APN = "data00.telnyx";  // APN officiel Telnyx (developers.telnyx.com)

XPowersPMU PMU;
TwoWire WireSHT = TwoWire(1);
bool shtPresent = false;

String at(const String &cmd, uint32_t timeoutMs = 1500) {
  while (Serial1.available()) Serial1.read();
  Serial1.print(cmd);
  Serial1.print("\r\n");
  String rep;
  uint32_t t0 = millis();
  while (millis() - t0 < timeoutMs) {
    while (Serial1.available()) rep += (char)Serial1.read();
    if (rep.indexOf("\r\nOK\r\n") >= 0 || rep.indexOf("ERROR") >= 0) break;
    delay(10);
  }
  rep.replace(cmd, "");
  rep.replace("\r\nOK\r\n", "");
  rep.trim();
  return rep;
}

bool modemRepond() {
  for (int i = 0; i < 5; i++) {
    while (Serial1.available()) Serial1.read();
    Serial1.print("AT\r\n");
    String r;
    uint32_t t0 = millis();
    while (millis() - t0 < 500) {
      while (Serial1.available()) r += (char)Serial1.read();
      if (r.indexOf("OK") >= 0) return true;
      delay(10);
    }
  }
  return false;
}

void allumerModem() {
  digitalWrite(MODEM_PWR, LOW);
  delay(100);
  digitalWrite(MODEM_PWR, HIGH);
  delay(1000);
  digitalWrite(MODEM_PWR, LOW);
}

bool lireSHT40(float &tC, float &hr) {
  WireSHT.beginTransmission(SHT_ADDR);
  WireSHT.write(0xFD);  // mesure haute precision
  if (WireSHT.endTransmission() != 0) return false;
  delay(12);
  if (WireSHT.requestFrom(SHT_ADDR, 6) != 6) return false;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = WireSHT.read();
  uint16_t rt = (b[0] << 8) | b[1];
  uint16_t rh = (b[3] << 8) | b[4];
  tC = -45.0f + 175.0f * rt / 65535.0f;
  hr = -6.0f + 125.0f * rh / 65535.0f;
  if (hr < 0) hr = 0;
  if (hr > 100) hr = 100;
  return true;
}

String etatReseau(const String &cereg) {
  // +CEREG: n,stat
  int v = cereg.lastIndexOf(',');
  if (v < 0) return "inconnu (" + cereg + ")";
  int stat = cereg.substring(v + 1).toInt();
  switch (stat) {
    case 0: return "pas inscrit, ne cherche pas";
    case 1: return "INSCRIT (reseau local)";
    case 2: return "recherche en cours...";
    case 3: return "REFUSE par le reseau (SIM pas encore activee ?)";
    case 5: return "INSCRIT (itinerance) - c'est normal avec Telnyx";
    default: return "etat " + String(stat);
  }
}

String signal(const String &csq) {
  // +CSQ: rssi,ber
  int p = csq.indexOf(':');
  int c = csq.indexOf(',');
  if (p < 0 || c < 0) return csq;
  int rssi = csq.substring(p + 1, c).toInt();
  if (rssi == 99) return "aucun signal";
  int dbm = -113 + 2 * rssi;
  String q = rssi >= 15 ? "bon" : rssi >= 10 ? "correct" : rssi >= 5 ? "faible" : "tres faible";
  return String(dbm) + " dBm (" + q + ")";
}

void setup() {
  Serial.begin(115200);
  delay(2500);
  Serial.println();
  Serial.println("=== PTM - test de la carte ===");

  if (!PMU.begin(Wire, AXP2101_SLAVE_ADDRESS, PMU_SDA, PMU_SCL)) {
    Serial.println("ERREUR : gestion d'alimentation introuvable.");
  } else {
    PMU.disableTSPinMeasure();
    PMU.setDC3Voltage(3000);   // alimentation du modem
    PMU.enableDC3();
    PMU.setBLDO1Voltage(3300); // convertisseur de niveau ESP32 <-> modem (ne jamais couper)
    PMU.enableBLDO1();
    Serial.println("Alimentation : OK");
  }

  WireSHT.begin(SHT_SDA, SHT_SCL, 100000);
  float t, h;
  shtPresent = lireSHT40(t, h);
  Serial.println(shtPresent ? "Capteur SHT40 : trouve" : "Capteur SHT40 : pas branche (normal pour l'instant)");

  pinMode(MODEM_PWR, OUTPUT);
  Serial1.begin(115200, SERIAL_8N1, MODEM_RXD, MODEM_TXD);
  Serial.println("Demarrage du modem...");
  if (!modemRepond()) {
    allumerModem();
    delay(3000);
  }
  if (!modemRepond()) {
    Serial.println("ERREUR : le modem ne repond pas. Verifie l'antenne et redemarre la carte.");
    return;
  }
  Serial.println("Modem : OK");
  at("ATE0");

  String cpin = at("AT+CPIN?");
  if (cpin.indexOf("READY") >= 0) {
    Serial.println("SIM : presente et lisible");
  } else {
    Serial.println("SIM : ABSENTE ou illisible (" + cpin + "). Debranche, verifie la carte SIM, rebranche.");
  }
  Serial.println("Numero de la SIM (ICCID) : " + at("AT+CCID"));

  at("AT+CFUN=0", 5000);
  at("AT+CNMP=38");   // LTE seulement
  at("AT+CMNB=1");    // LTE-M (Cat-M)
  at("AT+CGDCONT=1,\"IP\",\"" + String(APN) + "\"");
  at("AT+CFUN=1", 5000);
  delay(2000);
  at("AT+COPS=0", 5000);  // choix automatique de l'operateur
  Serial.println("Point d'acces : " + String(APN));
  Serial.println("Recherche du reseau LTE-M (peut prendre 1 a 3 minutes)...");
}

void loop() {
  static uint32_t dernier = 0;
  if (millis() - dernier < 10000) return;
  dernier = millis();

  Serial.println("------------------------------");
  Serial.println("SIM     : " + at("AT+CPIN?"));
  Serial.println("Radio   : " + at("AT+CFUN?") + "  (1 = allumee)");
  Serial.println("Signal  : " + signal(at("AT+CSQ")));
  Serial.println("Reseau  : " + etatReseau(at("AT+CEREG?")));
  String cops = at("AT+COPS?", 3000);
  if (cops.indexOf('"') >= 0) Serial.println("Operateur : " + cops);

  float t, h;
  if (shtPresent || lireSHT40(t, h)) {
    if (lireSHT40(t, h)) {
      shtPresent = true;
      Serial.printf("Humidite : %.1f %%   Temperature : %.1f C\n", h, t);
    }
  }
}
