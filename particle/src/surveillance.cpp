// PTM - Surveillance PLS sur carte Particle Boron (BRN404X)
// Le boitier s'alimente sur la prise des barres de la boite Dampp-Chaser (pas de batterie).
// A chaque mise sous tension, puis toutes les 15 min, il publie l'evenement "pls" :
//   {"humidite":45.2,"temperature":20.1,"signal_dbm":-95,"version":"boron-1","uptime_s":123}
// Un webhook Particle relaie cet evenement vers Ivo (POST /api/surveillance/particle).
// Capteur SHT40 : VIN -> 3V3, GND -> GND, SDA -> SDA (D0), SCL -> SCL (D1).

#include "Particle.h"

SYSTEM_THREAD(ENABLED);
SerialLogHandler journal(LOG_LEVEL_INFO);

const char *VERSION = "boron-1";
const uint8_t SHT_ADDR = 0x44;
const std::chrono::minutes INTERVALLE = 15min;

unsigned long dernierEnvoi = 0;
bool premierEnvoiFait = false;

// Mesure haute precision du SHT40 (commande 0xFD). Retourne false si absent ou illisible.
bool lireSHT40(float &hum, float &temp) {
  Wire.beginTransmission(SHT_ADDR);
  Wire.write(0xFD);
  if (Wire.endTransmission() != 0) return false;
  delay(10);
  if (Wire.requestFrom(SHT_ADDR, (uint8_t)6) != 6) return false;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  uint16_t t = (b[0] << 8) | b[1];
  uint16_t h = (b[3] << 8) | b[4];
  temp = -45.0f + 175.0f * t / 65535.0f;
  hum = -6.0f + 125.0f * h / 65535.0f;
  if (hum < 0) hum = 0;
  if (hum > 100) hum = 100;
  return true;
}

void envoyer() {
  float hum = 0, temp = 0;
  bool capteur = lireSHT40(hum, temp);
  CellularSignal sig = Cellular.RSSI();
  int dbm = (int)sig.getStrengthValue();

  char buf[160];
  JSONBufferWriter w(buf, sizeof(buf) - 1);
  w.beginObject();
  if (capteur) {
    w.name("humidite").value(hum, 1);
    w.name("temperature").value(temp, 1);
  }
  if (dbm < 0) w.name("signal_dbm").value(dbm);
  w.name("version").value(VERSION);
  w.name("uptime_s").value((unsigned)System.uptime());
  w.endObject();
  w.buffer()[std::min(w.bufferSize(), w.dataSize())] = 0;

  if (Particle.publish("pls", buf)) {
    Log.info("Envoi reussi : %s", buf);
    dernierEnvoi = millis();
    premierEnvoiFait = true;
  } else {
    Log.warn("Envoi refuse, nouvel essai dans 1 min");
    dernierEnvoi = millis() - INTERVALLE.count() * 60000UL + 60000UL;
  }
}

void setup() {
  Wire.begin();
  Particle.connect();
}

void loop() {
  if (!Particle.connected()) return;
  if (!premierEnvoiFait || millis() - dernierEnvoi >= (unsigned long)INTERVALLE.count() * 60000UL) {
    envoyer();
  }
}
