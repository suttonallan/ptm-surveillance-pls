// PTM - Surveillance PLS, carte LilyGO T-SIM7080G-S3
// 1) allume le modem, 2) lit la SIM, 3) cherche le reseau LTE-M,
// 4) lit le capteur SHT40 s'il est branche (SDA=IO21, SCL=IO47).
// 5) lit le capteur AHT20 de la piece s'il est branche (memes fils que le SHT40).
// 6) garde une lecture par heure en memoire et envoie un bilan par jour (memoire.h) ;
//    sur pile (barres eteintes), la carte dort entre les lectures.
// Rien n'est ecrit dans la memoire de la carte.

#include <Arduino.h>
#include <Wire.h>
#include <time.h>
#include "driver/rtc_io.h"
#include "esp_system.h"
#define XPOWERS_CHIP_AXP2101
#include "XPowersLib.h"
#include "memoire.h"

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

// Capteur AHT20 : memes broches que le SHT40, adresse differente. Avec un SHT40, il mesure la piece ;
// seul, il sert de capteur dans le piano (cartes de l'ecole)
#define AHT_ADDR 0x38

// Sonde collee sur la chauffe du bac (facultative) : thermistance 10 k entre le 3,3 V (DC1) et IO10,
// resistance de 10 k entre IO10 et la masse. Tiede = le bac humidifie. Froide, barres eteintes
// = plus rien ne travaille (debranche, bac vide ou chauffe en panne).
#define BARRE_ADC 9  // version d'etude : meme montage, sonde sur une barre de deshumidification
#define BAC_ADC 10  // pas IO1 ni IO2 : tirees vers le haut par 2 k (camera), voir le schema LilyGO

// Version d'etude : AHT20 de la piece sur ses propres fils (meme adresse que celui du piano)
#define PIECE_SDA 13
#define PIECE_SCL 14

// Point d'acces Telnyx
const char *APN = "data00.telnyx";  // APN officiel Telnyx (developers.telnyx.com)

XPowersPMU PMU;
TwoWire WireSHT = TwoWire(1);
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
const char *VERSION = "pilote-8";

// --- Economie de la pile -------------------------------------------------------
// Une lecture par heure et a chaque bascule, gardee en memoire ; un bilan par jour.
// Les regles (quand lire, quand envoyer) sont dans memoire.h.
// Barres allumees : la carte reste eveillee, modem eteint entre les bilans.
// Barres eteintes : la carte dort. Elle se reveille des que le courant des barres revient,
// et aux 15 min, une fraction de seconde, pour verifier ce courant elle-meme.
const uint32_t COUP_D_OEIL_S = LECTURE_S;
const uint32_t SESSION_PILE_MS = 4UL * 60UL * 1000UL;     // recherche du reseau, sur pile
const uint32_t SESSION_BARRES_MS = 15UL * 60UL * 1000UL;  // recherche du reseau, sur les barres
const uint16_t PILE_FAIBLE_MV = 3300;  // sous ce seuil : un dernier message, puis plus de radio

// Survit au sommeil et a un redemarrage du programme, pas a une coupure totale du courant.
RTC_NOINIT_ATTR Memoire mem;
bool pmuOk = false;
uint16_t pileRepos = 0;  // tension lue modem eteint (0 = pas de pile)

// Secondes depuis la mise sous tension, sommeil compris.
uint32_t maintenantS() { return (uint32_t)time(nullptr) + mem.decalage; }

// Sans puce d'alimentation lisible, on suppose le courant present : la carte ne dort pas.
bool barresAllumees() { return !pmuOk || PMU.isVbusIn(); }

uint16_t lirePile() {
  if (!pmuOk || !PMU.isBatteryConnect()) return 0;
  return PMU.getBattVoltage();
}

// Capteur dans le piano : le SHT40, ou l'AHT20 si aucun SHT40 n'a jamais repondu sur cette carte.
bool lirePiano(float &tC, float &hr) {
  if (lireSHT40(tC, hr)) { mem.shtVu = 1; return true; }
  return !mem.shtVu && lireAHT20(tC, hr);
}

// Change de paire de fils. WireSHT.end() ne detache pas les anciennes broches : sans ces
// pinMode, les deux capteurs repondraient en meme temps.
void busCapteurs(int sda, int scl, int vieuxSda, int vieuxScl) {
  WireSHT.end();
  pinMode(vieuxSda, INPUT_PULLUP);
  pinMode(vieuxScl, INPUT_PULLUP);
  WireSHT.begin(sda, scl, 100000);
}

bool lireSonde(int broche, float &c) {
  // Sans sonde, la broche flotte : elle garde la charge qu'on vient de lui donner. Avec la sonde,
  // les deux lectures sont presque egales. (La lecture analogique coupe elle-meme le tirage interne.)
  analogReadMilliVolts(broche);
  pinMode(broche, INPUT_PULLDOWN);
  delay(5);
  int bas = analogReadMilliVolts(broche);
  pinMode(broche, INPUT_PULLUP);
  delay(5);
  int haut = analogReadMilliVolts(broche);
  if (abs(haut - bas) > 300) return false;
  delay(5);
  uint32_t mv = 0;
  for (int i = 0; i < 16; i++) mv += analogReadMilliVolts(broche);
  return temperatureBac(mv / 16.0f, c);
}

int16_t x10(float v) { return (int16_t)lroundf(v * 10); }

// AHT20 de la piece : sur ses propres fils, sinon a cote d'un SHT40 (carte d'Allan).
bool lirePiece(float &tC, float &hr) {
  busCapteurs(PIECE_SDA, PIECE_SCL, SHT_SDA, SHT_SCL);
  bool ok = lireAHT20(tC, hr);
  busCapteurs(SHT_SDA, SHT_SCL, PIECE_SDA, PIECE_SCL);
  if (ok) return true;
  float a, b;
  return lireSHT40(a, b) && lireAHT20(tC, hr);
}

// Note l'etat des barres et prend une lecture s'il le faut.
void observer() {
  uint32_t t = maintenantS();
  bool barres = barresAllumees();
  if (!lectureDue(mem, t, barres)) return;
  float c = 0, h = 0;
  Lecture l = {t, -1, 0, PAS_LU, PAS_LU, PAS_LU, 0, (uint8_t)(barres ? 1 : 0)};
  if (lirePiano(c, h)) { l.h10 = x10(h); l.c10 = x10(c); }
  float s;
  if (lireSonde(BAC_ADC, s)) l.b10 = x10(s);
  if (lireSonde(BARRE_ADC, s)) l.r10 = x10(s);
  float tp, hp;
  if (lirePiece(tp, hp)) { l.ph10 = x10(hp); l.pc10 = x10(tp); }
  ajouterLecture(mem, l);
  Serial.printf("Lecture %u : barres %s, piano %.1f %% %.1f C\n", mem.n, barres ? "allumees" : "eteintes", l.h10 / 10.0, l.c10 / 10.0);
  if (l.b10 != PAS_LU) Serial.printf("  sonde du bac   : %.1f C\n", l.b10 / 10.0);
  if (l.r10 != PAS_LU) Serial.printf("  sonde de barre : %.1f C\n", l.r10 / 10.0);
  if (l.ph10 != PAS_LU) Serial.printf("  piece          : %.1f %% %.1f C\n", l.ph10 / 10.0, l.pc10 / 10.0);
}

// Sur l'etabli : tous les capteurs en direct, aux 5 s, tant que la carte a du courant.
// Rien n'est garde en memoire ni envoye.
void afficherDirect() {
  static uint32_t dernier = 0;
  if (!barresAllumees() || (dernier && millis() - dernier < 5000)) return;
  dernier = millis();
  float a, b;
  String l = "EN DIRECT | piano : ";
  l += lirePiano(a, b) ? String(b, 1) + " % " + String(a, 1) + " C" : String("absent");
  l += " | bac : ";
  l += lireSonde(BAC_ADC, a) ? String(a, 1) + " C" : String("absente");
  l += " | barre : ";
  l += lireSonde(BARRE_ADC, a) ? String(a, 1) + " C" : String("absente");
  l += " | piece : ";
  l += lirePiece(a, b) ? String(b, 1) + " % " + String(a, 1) + " C" : String("absent");
  uint16_t mv = lirePile();
  l += " | pile : " + (mv ? String(mv) + " mV" : String("absente"));
  Serial.println(l);
}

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
  if (r.indexOf('\n', i) < 0) r += attendre("\n", 3000);  // ligne arrivee en deux morceaux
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


void eteindreModem() {
  Serial1.print("AT+CPOWD=1\r\n");
  attendre("POWER DOWN", 5000);
  delay(2000);
  if (pmuOk) PMU.disableDC3();  // courant coupe : un modem fige repart a neuf
}

bool demarrerModem() {
  if (pmuOk) {
    PMU.setDC3Voltage(3000);   // alimentation du modem
    PMU.enableDC3();
    PMU.setBLDO1Voltage(3300); // convertisseur de niveau ESP32 <-> modem (ne jamais couper)
    PMU.enableBLDO1();
  }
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
    Serial.println("ERREUR : le modem ne repond pas.");
    return false;
  }
  Serial.println("Modem : OK");
  at("ATE0");
  String cpin = at("AT+CPIN?");
  for (int i = 0; i < 10 && cpin.indexOf("READY") < 0; i++) {  // la SIM met parfois quelques secondes
    delay(1000);
    cpin = at("AT+CPIN?");
  }
  if (cpin.indexOf("READY") >= 0) Serial.println("SIM : presente et lisible");
  else Serial.println("SIM : ABSENTE ou illisible (" + cpin + "). Debranche, verifie la carte SIM, rebranche.");
  for (int i = 0; i < 5; i++) {
    String lu = at("AT+CCID");
    lu.replace("+CCID:", "");
    lu.trim();
    if (lu.length() >= 18 && lu.indexOf("ERROR") < 0) { iccid = lu; break; }
    delay(1000);
  }
  Serial.println("Numero de la SIM (ICCID) : " + iccid);
  if (iccid.length() < 18) return false;  // sans numero, Ivo refuserait le message
  at("AT+CFUN=0", 5000);
  at("AT+CNMP=38");   // LTE seulement
  at("AT+CMNB=1");    // LTE-M (Cat-M)
  at("AT+CGDCONT=1,\"IP\",\"" + String(APN) + "\"");
  at("AT+CFUN=1", 5000);
  delay(2000);
  at("AT+COPS=0", 5000);  // choix automatique de l'operateur
  Serial.println("Point d'acces : " + String(APN));
  Serial.println("Recherche du reseau LTE-M (peut prendre 1 a 3 minutes)...");
  return true;
}

uint32_t debutSession = 0;

// Un message : l'etat actuel, puis autant de lectures gardees que la limite de 1024 caracteres permet.
// « lectures » : age en secondes, humidite x10 (-1 = pas lue), temperature x10, barres,
// puis, s'ils existent : bac x10, barre x10, humidite et temperature de la piece x10 ; separees par « ; ».
String composer(int &nb) {
  uint32_t t = maintenantS();
  bool barres = barresAllumees();
  String csq = at("AT+CSQ");
  int p = csq.indexOf(':'), c = csq.indexOf(',');
  int rssi = (p >= 0 && c > p) ? csq.substring(p + 1, c).toInt() : 99;
  String corps = "{\"iccid\":\"" + iccid + "\",\"version\":\"" + String(VERSION) + "\",\"uptime_s\":" + String(t);
  if (rssi != 99) corps += ",\"signal_dbm\":" + String(-113 + 2 * rssi);
  corps += ",\"barres\":" + String(barres ? 1 : 0);
  corps += ",\"barres_off_s\":" + String(barres ? 0 : t - mem.barresVues);
  // Avec une pile, le silence normal dure jusqu'a 24 h. Sans pile, la carte s'eteint avec les barres.
  if (pileRepos > 0) corps += ",\"bilan_h\":" + String(BILAN_MAX_S / HEURE_S) + ",\"pile_mv\":" + String(pileRepos);
  float a, b;
  if (lirePiano(a, b)) corps += ",\"humidite\":" + String(b, 1) + ",\"temperature\":" + String(a, 1);
  if (lirePiece(a, b)) corps += ",\"piece_humidite\":" + String(b, 1) + ",\"piece_temperature\":" + String(a, 1);
  if (lireSonde(BAC_ADC, a)) corps += ",\"bac_temperature\":" + String(a, 1);
  if (lireSonde(BARRE_ADC, a)) corps += ",\"barre_temperature\":" + String(a, 1);
  // Duree de la recherche du reseau et essais rates : pour choisir le modem et la pile de la beta.
  corps += ",\"recherche_s\":" + String((millis() - debutSession) / 1000) + ",\"echecs\":" + String(mem.echecs > 0 ? mem.echecs - 1 : 0);
  if (mem.test > 0) corps += ",\"test\":1,\"test_s\":" + String(t - mem.testDebut);
  corps += ",\"lectures\":\"";
  nb = 0;
  while (nb < mem.n) {
    const Lecture &l = mem.l[nb];
    String un = String(nb ? ";" : "") + String(t - l.t) + "," + String(l.h10) + "," + String(l.c10) + "," + String(l.barres);
    for (int16_t v : {l.b10, l.r10, l.ph10, l.ph10 == PAS_LU ? PAS_LU : l.pc10}) un += "," + (v == PAS_LU ? String("") : String(v));
    while (un.endsWith(",")) un.remove(un.length() - 1);  // capteurs absents : rien a envoyer
    if (corps.length() + un.length() > 1000) break;
    corps += un;
    nb++;
  }
  corps += "\"}";
  return corps;
}

// Allume le modem, envoie tout ce qui est en memoire, eteint le modem.
void session() {
  bool surPile = !barresAllumees();
  debutSession = millis();
  if (surPile && pileRepos > 0 && pileRepos < PILE_FAIBLE_MV) mem.faibleTentee = 1;
  // Note l'echec d'avance : si la carte redemarre pendant l'envoi, elle attendra au lieu de boucler.
  noterEchecEnvoi(mem, maintenantS(), !surPile);
  bool reussi = false;
  if (demarrerModem()) {
    uint32_t debut = millis(), limite = surPile ? SESSION_PILE_MS : SESSION_BARRES_MS;
    int essais = 0;
    while (!reussi && essais < 3 && millis() - debut < limite) {
      observer();
      afficherDirect();
      String cereg = at("AT+CEREG?");
      Serial.println("Signal  : " + signal(at("AT+CSQ")) + "   Reseau : " + etatReseau(cereg));
      if (!(cereg.endsWith(",1") || cereg.endsWith(",5"))) {
        delay(3000);
        continue;
      }
      String cops = at("AT+COPS?", 3000);
      if (cops.indexOf('"') >= 0) Serial.println("Operateur : " + cops);
      essais++;
      // Plusieurs messages de suite s'il y a beaucoup de lectures.
      for (int lot = 0; lot < 16; lot++) {
        int nb = 0;
        bool barres = barresAllumees();
        if (!envoyer(composer(nb))) break;
        retirerLectures(mem, nb);
        noterSucces(mem, maintenantS(), barres);
        if (lot == 0) noterTest(mem, maintenantS(), barres);
        reussi = true;
        if (mem.n == 0) break;
      }
    }
  }
  if (!reussi) reporterEssai(mem, maintenantS(), barresAllumees());
  eteindreModem();
  Serial.println(reussi ? "Bilan envoye, modem eteint." : "Envoi impossible : nouvel essai plus tard, rien n'est perdu.");
}

bool pileFaible() { return pileRepos > 0 && pileRepos < PILE_FAIBLE_MV; }

void setup() {
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  bool reveil = cause != ESP_SLEEP_WAKEUP_UNDEFINED;
  Serial.begin(115200);
  if (!reveil) delay(2500);
  Serial.println();
  Serial.println("=== PTM - surveillance PLS, " + String(VERSION) + " ===");

  esp_reset_reason_t rr = esp_reset_reason();
  if (rr == ESP_RST_POWERON) mem.magie = 0;  // memoire vive au hasard apres une coupure totale
  bool neuve = mem.magie != MAGIE;  // memoire effacee : carte neuve ou programme change
  memoirePrete(mem, (uint32_t)time(nullptr));

  WireSHT.begin(SHT_SDA, SHT_SCL, 100000);
  pinMode(MODEM_PWR, OUTPUT);
  Serial1.begin(115200, SERIAL_8N1, MODEM_RXD, MODEM_TXD);

  for (int i = 0; i < 5 && !pmuOk; i++) {
    pmuOk = PMU.begin(Wire, AXP2101_SLAVE_ADDRESS, PMU_SDA, PMU_SCL);
    if (!pmuOk) delay(200);
  }
  if (!pmuOk) {  // on redort 15 min plutot que de rester eveille et de vider la pile
    Serial.println("ERREUR : gestion d'alimentation introuvable. Nouvel essai dans 15 min.");
    if (!reveil) delay(60000);  // laisse le temps de reinstaller le programme par USB
    esp_sleep_enable_timer_wakeup((uint64_t)COUP_D_OEIL_S * 1000000ULL);
    esp_deep_sleep_start();
  }
  pinMode(PMU_IRQ, INPUT_PULLUP);
  // Reveil par le retour du courant : laisser le chargeur se stabiliser avant de le lire.
  if (cause == ESP_SLEEP_WAKEUP_EXT0) delay(1000);
  bool barres = PMU.isVbusIn();
  observer();
  // Redemarrage anormal sur pile (tension qui chute quand le modem emet, blocage) :
  // attendre au lieu de recommencer tout de suite et de vider la pile.
  if (!barres && (rr == ESP_RST_BROWNOUT || rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT ||
                  rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT))
    noterEchecEnvoi(mem, maintenantS(), false);
  if (!barres && rr == ESP_RST_BROWNOUT) mem.effondree = 1;
  // Coupure totale puis demarrage sur pile : peut-etre une pile a bout. On attend 1 h.
  if (!barres && rr == ESP_RST_POWERON) noterEchecEnvoi(mem, maintenantS(), false);
  // Programme reinstalle par USB : un message tout de suite, pour confirmer.
  // (pas apres un blocage ou une chute de tension : la carte tournerait en rond)
  bool anormal = rr == ESP_RST_BROWNOUT || rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT;
  if (barres && !reveil && !anormal && rr != ESP_RST_SW) { mem.dejaEnvoye = 0; mem.essaiApres = 0; }
  if (neuve || (!reveil && !anormal && rr != ESP_RST_SW)) commencerTest(mem, maintenantS());
  Serial.printf("Cause du demarrage : %d, lectures en memoire : %u\n", (int)rr, mem.n);
  // Simple coup d'oeil : toujours sur pile, rien a envoyer. Pile supposee bonne ; verifiee plus bas.
  if (!barres && !envoiDu(mem, maintenantS(), false, false)) dormir();

  PMU.disableTSPinMeasure();
  PMU.enableBattDetection();
  PMU.enableBattVoltageMeasure();
  PMU.enableVbusVoltageMeasure();
  // Pile 18650 : recharge a 4,2 V, 500 mA.
  PMU.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V2);
  PMU.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_500MA);
  delay(300);
  Serial.println("Alimentation : OK");
}

void loop() {
  observer();
  bool barres = barresAllumees();
  pileRepos = lirePile();
  if (envoiDu(mem, maintenantS(), barres, pileFaible())) {
    session();
  } else if (!barres) {
    dormir();
  }
  afficherDirect();
  delay(barresAllumees() ? 1000 : 100);
}
