// PTM - Test de la carte LilyGO T-SIM7080G-S3
// 1) allume le modem, 2) lit la SIM, 3) cherche le reseau LTE-M,
// 4) lit le capteur SHT40 s'il est branche (SDA=IO21, SCL=IO47).
// 5) lit le capteur AHT20 de la piece s'il est branche (memes fils que le SHT40).
// 6) sur pile (barres eteintes), dort entre les messages pour economiser la pile.
// Rien n'est ecrit dans la memoire de la carte.

#include <Arduino.h>
#include <Wire.h>
#include <time.h>
#include "driver/rtc_io.h"
#include "esp_system.h"
#define XPOWERS_CHIP_AXP2101
#include "XPowersLib.h"

// Broches internes de la carte (schema LilyGO)
#define PMU_SDA 15
#define PMU_SCL 7
#define MODEM_PWR 41
#define MODEM_RXD 4
#define MODEM_TXD 5
#define PMU_IRQ 6  // passe a 0 quand le courant des barres revient

// Capteur SHT40 (fils soudes)
#define SHT_SDA 21
#define SHT_SCL 47
#define SHT_ADDR 0x44

// Capteur AHT20 de la piece (facultatif) : memes broches que le SHT40, adresse differente
#define AHT_ADDR 0x38

// Point d'acces Telnyx
const char *APN = "data00.telnyx";  // APN officiel Telnyx (developers.telnyx.com)

XPowersPMU PMU;
TwoWire WireSHT = TwoWire(1);
bool shtPresent = false;
String iccid;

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

uint8_t crcAHT(const uint8_t *d, int n) {
  uint8_t c = 0xFF;
  for (int i = 0; i < n; i++) {
    c ^= d[i];
    for (int k = 0; k < 8; k++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x31) : (uint8_t)(c << 1);
  }
  return c;
}

// Capteur de la piece. Retourne false s'il est absent, occupe ou illisible :
// le message part alors sans ces valeurs, comme avant.
bool lireAHT20(float &tC, float &hr) {
  if (WireSHT.requestFrom(AHT_ADDR, 1) != 1) return false;
  uint8_t etat = WireSHT.read();
  if (!(etat & 0x08)) {  // pas encore calibre depuis la mise sous tension
    WireSHT.beginTransmission(AHT_ADDR);
    WireSHT.write(0xBE);
    WireSHT.write(0x08);
    WireSHT.write(0x00);
    if (WireSHT.endTransmission() != 0) return false;
    delay(10);
  }
  WireSHT.beginTransmission(AHT_ADDR);
  WireSHT.write(0xAC);
  WireSHT.write(0x33);
  WireSHT.write(0x00);
  if (WireSHT.endTransmission() != 0) return false;
  delay(90);
  if (WireSHT.requestFrom(AHT_ADDR, 7) != 7) return false;
  uint8_t b[7];
  for (int i = 0; i < 7; i++) b[i] = WireSHT.read();
  if ((b[0] & 0x80) || crcAHT(b, 6) != b[6]) return false;
  uint32_t rh = ((uint32_t)b[1] << 12) | ((uint32_t)b[2] << 4) | (b[3] >> 4);
  uint32_t rt = ((uint32_t)(b[3] & 0x0F) << 16) | ((uint32_t)b[4] << 8) | b[5];
  hr = 100.0f * rh / 1048576.0f;
  tC = 200.0f * rt / 1048576.0f - 50.0f;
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


// Attend un texte precis dans la reponse du modem
String attendre(const char *cle, uint32_t timeoutMs) {
  String r;
  uint32_t t0 = millis();
  while (millis() - t0 < timeoutMs) {
    while (Serial1.available()) r += (char)Serial1.read();
    if (r.indexOf(cle) >= 0 || r.indexOf("ERROR") >= 0) break;
    delay(10);
  }
  return r;
}

String cmd(const String &c, const char *cle, uint32_t timeoutMs) {
  while (Serial1.available()) Serial1.read();
  Serial1.print(c);
  Serial1.print("\r\n");
  return attendre(cle, timeoutMs);
}

// Envoi d'un message a Ivo (HTTPS, avec SNI pour Render)
const char *HOTE = "assistant-gazelle-v5-api.onrender.com";
const char *CHEMIN = "/api/surveillance/message";
const char *VERSION = "pilote-6";

// --- Economie de la pile -------------------------------------------------------
// Barres allumees : rien ne change, un message aux 15 min et la pile se recharge.
// Barres eteintes : un message, puis la carte dort, modem coupe. Elle se reveille
//   - des que le courant des barres revient (signal de la puce d'alimentation) ;
//   - aux 10 min, une fraction de seconde, pour verifier ce courant elle-meme ;
//   - aux 4 h pour envoyer un message (l'alerte de silence est a 8 h).
const uint32_t ENVOI_PILE_S = 4UL * 3600UL;
const uint32_t REESSAI_S = 3600UL;             // envoi rate sur pile : on reessaie 1 h plus tard
const uint32_t COUP_D_OEIL_S = 600UL;
const uint32_t EVEIL_MAX_MS = 5UL * 60UL * 1000UL;  // sur pile : aucun nouvel essai d'envoi apres 5 min d'eveil
const uint16_t PILE_FAIBLE_MV = 3300;          // sous ce seuil : un dernier message, puis plus rien

// Gardes pendant le sommeil, effaces a la mise sous tension.
RTC_DATA_ATTR uint32_t prochainEnvoi = 0;
RTC_DATA_ATTR bool faibleAnnoncee = false;
bool pmuOk = false;
uint16_t pileRepos = 0;  // tension lue avant d'allumer le modem (0 = pas de pile)

// Secondes depuis la mise sous tension, sommeil compris.
uint32_t maintenantS() { return (uint32_t)time(nullptr); }

void dormir() {
  Serial.println("Sur pile : la carte s'endort.");
  Serial.flush();
  PMU.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
  PMU.enableIRQ(XPOWERS_AXP2101_VBUS_INSERT_IRQ);
  PMU.clearIrqStatus();
  // Le courant est revenu entre-temps : on repart normalement au lieu de dormir.
  if (PMU.isVbusIn()) ESP.restart();
  // Circuits inutilises (exemple officiel LilyGO). DC1 (carte et capteur) et BLDO1 restent allumes.
  PMU.disableDC3();
  PMU.disableDC2();
  PMU.disableDC4();
  PMU.disableDC5();
  PMU.disableALDO1();
  PMU.disableALDO2();
  PMU.disableALDO3();
  PMU.disableALDO4();
  PMU.disableBLDO2();
  PMU.disableCPUSLDO();
  PMU.disableDLDO1();
  PMU.disableDLDO2();
  PMU.disableBattVoltageMeasure();
  PMU.disableVbusVoltageMeasure();
  rtc_gpio_pullup_en((gpio_num_t)PMU_IRQ);
  rtc_gpio_pulldown_dis((gpio_num_t)PMU_IRQ);
  delay(5);
  // Signal deja a 0 : il reveillerait la carte sans arret. On se fie alors a la minuterie seule.
  if (digitalRead(PMU_IRQ) == HIGH) esp_sleep_enable_ext0_wakeup((gpio_num_t)PMU_IRQ, 0);
  esp_sleep_enable_timer_wakeup((uint64_t)COUP_D_OEIL_S * 1000000ULL);
  esp_deep_sleep_start();
}

void eteindreModemEtDormir(uint32_t prochainDansS) {
  prochainEnvoi = maintenantS() + prochainDansS;
  Serial1.print("AT+CPOWD=1\r\n");
  attendre("POWER DOWN", 5000);
  delay(2000);
  dormir();
}

// Echec sur pile. Pile faible : on ne reessaie plus avant le retour des barres.
void noterEchec() {
  if (pileRepos > 0 && pileRepos < PILE_FAIBLE_MV) faibleAnnoncee = true;
}

bool envoyer(const String &corps) {
  Serial.println(">>> Envoi du message a Ivo...");
  cmd("AT+CNCFG=0,1,\"" + String(APN) + "\"", "OK", 2000);
  String act = cmd("AT+CNACT=0,1", "+APP PDP: 0,ACTIVE", 15000);
  String ip = at("AT+CNACT?");
  if (ip.indexOf("0,1,") < 0) {
    Serial.println("Connexion Internet : ECHEC (" + ip + ")");
    return false;
  }
  Serial.println("Connexion Internet : OK " + ip);
  cmd("AT+SHDISC", "OK", 2000);
  cmd("AT+CSSLCFG=\"sslversion\",1,3", "OK", 2000);
  cmd("AT+CSSLCFG=\"sni\",1,\"" + String(HOTE) + "\"", "OK", 2000);
  cmd("AT+SHSSL=1,\"\"", "OK", 2000);
  cmd("AT+SHCONF=\"URL\",\"https://" + String(HOTE) + "\"", "OK", 2000);
  cmd("AT+SHCONF=\"BODYLEN\",1024", "OK", 2000);
  cmd("AT+SHCONF=\"HEADERLEN\",350", "OK", 2000);
  String c = cmd("AT+SHCONN", "OK", 20000);
  if (c.indexOf("OK") < 0) {
    Serial.println("Connexion au serveur : ECHEC (" + c + ")");
    return false;
  }
  cmd("AT+SHCHEAD", "OK", 2000);
  cmd("AT+SHAHEAD=\"Content-Type\",\"application/json\"", "OK", 2000);
  String p = cmd("AT+SHBOD=" + String(corps.length()) + ",10000", ">", 5000);
  if (p.indexOf(">") >= 0) {
    Serial1.print(corps);
    attendre("OK", 5000);
  }
  String r = cmd("AT+SHREQ=\"" + String(CHEMIN) + "\",3", "+SHREQ:", 90000);  // Render peut mettre 60 s a se reveiller
  int i = r.indexOf("+SHREQ:");
  if (i < 0) {
    Serial.println("Reponse du serveur : aucune (" + r + ")");
    cmd("AT+SHDISC", "OK", 2000);
    return false;
  }
  String ligne = r.substring(i);
  ligne.trim();
  Serial.println("Reponse du serveur : " + ligne);
  int v2 = ligne.lastIndexOf(',');
  int lon = ligne.substring(v2 + 1).toInt();
  bool ok = ligne.indexOf(",200,") >= 0;
  if (lon > 0) {
    String d = cmd("AT+SHREAD=0," + String(lon > 600 ? 600 : lon), "OK", 8000);
    Serial.println("Reponse d'Ivo : " + d.substring(0, 200));
  }
  cmd("AT+SHDISC", "OK", 2000);
  Serial.println(ok ? ">>> ENVOI REUSSI : Ivo a recu le message." : ">>> Envoi : Ivo n'a pas repondu 200.");
  return ok;
}

void setup() {
  bool reveil = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED;
  Serial.begin(115200);
  if (!reveil) delay(2500);
  Serial.println();
  Serial.println("=== PTM - test de la carte ===");

  if (!PMU.begin(Wire, AXP2101_SLAVE_ADDRESS, PMU_SDA, PMU_SCL)) {
    Serial.println("ERREUR : gestion d'alimentation introuvable.");
    if (reveil) {  // modem encore coupe : on redort 10 min plutot que de tourner en rond
      esp_sleep_enable_timer_wakeup((uint64_t)COUP_D_OEIL_S * 1000000ULL);
      esp_deep_sleep_start();
    }
  } else {
    pmuOk = true;
    pinMode(PMU_IRQ, INPUT_PULLUP);
    // Reveil par le retour du courant : laisser le chargeur se stabiliser avant de le lire.
    if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0) delay(1000);
    bool barres = PMU.isVbusIn();
    if (barres) {
      faibleAnnoncee = false;
    } else if (reveil && maintenantS() < prochainEnvoi) {
      dormir();  // simple coup d'oeil : toujours sur pile, rien a envoyer
    }
    // Redemarrage anormal sur pile (tension qui chute quand le modem emet, blocage) :
    // attendre 1 h au lieu de recommencer tout de suite et de vider la pile.
    esp_reset_reason_t rr = esp_reset_reason();
    if (!barres && (rr == ESP_RST_BROWNOUT || rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT ||
                    rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT)) {
      if (rr == ESP_RST_BROWNOUT) faibleAnnoncee = true;  // sans effet si la pile au repos est a 3300 mV ou plus
      prochainEnvoi = maintenantS() + REESSAI_S;
      dormir();
    }
    PMU.disableTSPinMeasure();
    PMU.enableBattDetection();
    PMU.enableBattVoltageMeasure();
    delay(300);
    pileRepos = PMU.isBatteryConnect() ? PMU.getBattVoltage() : 0;
    // Pile faible deja annoncee, ou redemarrage force par une pile trop basse : ne pas rallumer le modem.
    if (!barres && pileRepos > 0 && pileRepos < PILE_FAIBLE_MV && (faibleAnnoncee || !reveil)) {
      prochainEnvoi = maintenantS() + ENVOI_PILE_S;
      dormir();
    }
    PMU.setDC3Voltage(3000);   // alimentation du modem
    PMU.enableDC3();
    PMU.setBLDO1Voltage(3300); // convertisseur de niveau ESP32 <-> modem (ne jamais couper)
    PMU.enableBLDO1();
    // Pile 18650 (facultative) : recharge à 4,2 V, 500 mA, mesure de sa tension.
    PMU.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V2);
    PMU.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_500MA);
    PMU.enableVbusVoltageMeasure();
    Serial.println("Alimentation : OK");
  }

  WireSHT.begin(SHT_SDA, SHT_SCL, 100000);
  float t, h;
  shtPresent = lireSHT40(t, h);
  Serial.println(shtPresent ? "Capteur SHT40 : trouve" : "Capteur SHT40 : pas branche (normal pour l'instant)");
  Serial.println(lireAHT20(t, h) ? "Capteur de la piece AHT20 : trouve" : "Capteur de la piece AHT20 : pas branche (facultatif)");

  pinMode(MODEM_PWR, OUTPUT);
  Serial1.begin(115200, SERIAL_8N1, MODEM_RXD, MODEM_TXD);
  Serial.println("Demarrage du modem...");
  // Comme les exemples LilyGO : on reessaie jusqu'a ~60 s, avec une impulsion
  // sur PWRKEY toutes les 10 tentatives (le modem met 5 a 10 s a demarrer).
  bool ok = false;
  for (int essai = 0; essai < 40 && !ok; essai++) {
    ok = modemRepond();
    if (!ok && essai % 10 == 0) {
      Serial.println("  impulsion de demarrage du modem...");
      allumerModem();
      delay(5000);
    }
  }
  if (!ok) {
    if (pmuOk && !PMU.isVbusIn()) {  // sur pile : on dort et on reessaie plus tard
      noterEchec();
      prochainEnvoi = maintenantS() + REESSAI_S;
      dormir();
    }
    Serial.println("ERREUR : le modem ne repond pas. Debranche la carte 10 s, puis rebranche.");
    delay(10000);
    ESP.restart();
  }
  Serial.println("Modem : OK");
  at("ATE0");

  String cpin = at("AT+CPIN?");
  if (cpin.indexOf("READY") >= 0) {
    Serial.println("SIM : presente et lisible");
  } else {
    Serial.println("SIM : ABSENTE ou illisible (" + cpin + "). Debranche, verifie la carte SIM, rebranche.");
  }
  iccid = at("AT+CCID");
  iccid.replace("+CCID:", "");
  iccid.trim();
  Serial.println("Numero de la SIM (ICCID) : " + iccid);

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
  String cereg = at("AT+CEREG?");
  Serial.println("Reseau  : " + etatReseau(cereg));
  String cops = at("AT+COPS?", 3000);
  if (cops.indexOf('"') >= 0) Serial.println("Operateur : " + cops);

  // Envoi : des que le reseau est trouve, puis toutes les 15 minutes tant que le courant est la.
  static uint32_t dernierEnvoi = 0;
  static bool dejaEnvoye = false;
  bool inscrit = cereg.endsWith(",1") || cereg.endsWith(",5");
  // Source du courant : prise des barres (VBUS) ou pile. Au changement, on envoie tout de suite :
  // le passage pile -> barres marque une reprise de la déshumidification.
  bool barres = PMU.isVbusIn();
  static int barresPrec = -1;
  static bool barresJamais = true;  // pas encore vu les barres allumees depuis ce reveil
  if (barresPrec != -1 && (int)barres != barresPrec) dejaEnvoye = false;
  barresPrec = barres;
  static uint32_t debutPile = 0;
  if (barres) debutPile = 0;
  else if (debutPile == 0) debutPile = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED && barresJamais ? 1 : millis();
  if (barres) barresJamais = false;
  bool tempsEcoule = pmuOk && !barres && millis() - debutPile > EVEIL_MAX_MS;
  if (inscrit && !tempsEcoule && (!dejaEnvoye || millis() - dernierEnvoi > 15UL * 60UL * 1000UL)) {
    dernierEnvoi = millis();
    String csq = at("AT+CSQ");
    int p = csq.indexOf(':'), c = csq.indexOf(',');
    int rssi = (p >= 0 && c > p) ? csq.substring(p + 1, c).toInt() : 99;
    String corps = "{\"iccid\":\"" + iccid + "\",\"version\":\"" + String(VERSION) + "\",\"uptime_s\":" + String(maintenantS());
    if (rssi != 99) corps += ",\"signal_dbm\":" + String(-113 + 2 * rssi);
    corps += ",\"barres\":" + String(barres ? 1 : 0);
    if (PMU.isBatteryConnect()) corps += ",\"pile_mv\":" + String(PMU.getBattVoltage());
    float th, hh;
    if (lireSHT40(th, hh)) corps += ",\"humidite\":" + String(hh, 1) + ",\"temperature\":" + String(th, 1);
    float tp, hp;
    if (lireAHT20(tp, hp)) corps += ",\"piece_humidite\":" + String(hp, 1) + ",\"piece_temperature\":" + String(tp, 1);
    corps += "}";
    if (envoyer(corps)) dejaEnvoye = true;
  }

  // Sur pile : des que le message est parti (ou apres 5 min sans succes), on dort.
  if (pmuOk && !PMU.isVbusIn()) {
    // dejaEnvoye ne compte que si ce message disait deja « sur pile » (barres == false).
    if (!barres && dejaEnvoye) {
      if (pileRepos > 0 && PMU.getBattVoltage() < PILE_FAIBLE_MV) faibleAnnoncee = true;
      eteindreModemEtDormir(ENVOI_PILE_S);
    } else if (!barres && millis() - debutPile > EVEIL_MAX_MS) {
      noterEchec();
      eteindreModemEtDormir(REESSAI_S);
    }
  }

  float t, h;
  if (shtPresent || lireSHT40(t, h)) {
    if (lireSHT40(t, h)) {
      shtPresent = true;
      Serial.printf("Humidite : %.1f %%   Temperature : %.1f C\n", h, t);
    }
  }
  if (lireAHT20(t, h)) Serial.printf("Piece : %.1f C   Humidite : %.1f %%\n", t, h);
}
