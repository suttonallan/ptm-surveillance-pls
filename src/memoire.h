// Memoire des lectures et decision d'envoyer. Aucun acces au materiel ici :
// ce fichier se teste sur un ordinateur (test/simulation.cpp).
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

// Le piano peut passer 24 h sans systeme. Il suffit donc de savoir, en un jour :
//   1. un bilan par jour, de preference pendant que les barres sont allumees (pile epargnee) ;
//   2. un message des que les barres sont eteintes depuis 24 h de suite. Ce n'est pas forcement
//      une panne : dans une piece tres chauffee, le bac humidifie sans arret et les barres peuvent
//      rester eteintes des jours. Ivo juge d'apres l'humidite et la chauffe du bac ;
//   3. un message quand elles reviennent apres ce signalement.
// Tension lue -> temperature de la chauffe du bac. false si la valeur n'a pas de sens.
inline bool temperatureBac(float mv, float &c, float r = 10000.0f, float r25 = 10000.0f, float b = 3977.0f) {
  if (mv < 100 || mv > 3200) return false;
  float ntc = r * (3300.0f - mv) / mv;
  c = 1.0f / (1.0f / 298.15f + logf(ntc / r25) / b) - 273.15f;
  return c > -20 && c < 95;
}

const uint32_t HEURE_S = 3600UL;
const uint32_t BILAN_BARRES_S = 20UL * HEURE_S;   // barres allumees : bilan des 20 h
const uint32_t BILAN_MAX_S = 24UL * HEURE_S;      // sinon, au plus tard a 24 h
const uint32_t BARRES_OFF_S = 24UL * HEURE_S;     // barres eteintes trop longtemps
const uint32_t LECTURE_S = 900UL;                 // version d'etude : aux 15 min, plus une a chaque bascule
const uint32_t TEST_PILE_S = 2700UL;              // test d'installation : 45 min apres la coupure
const uint32_t COUPURE_TEST_S = 600UL;            // plus court : changement de prise ou faux contact
const uint8_t RETOURS_TEST = 3;
const int16_t PAS_LU = -9999;
const int MAX_LECTURES = 300;
const uint32_t MAGIE = 0x50544D3DUL;  // a changer chaque fois que la structure Memoire change

struct Lecture {
  uint32_t t;      // secondes depuis la mise sous tension
  int16_t h10;     // humidite x 10, -1 = pas lue
  int16_t c10;     // temperature x 10
  int16_t b10;     // chauffe du bac x 10, PAS_LU si la sonde est absente
  int16_t r10;     // barre de deshumidification x 10, PAS_LU si la sonde est absente
  int16_t ph10;    // humidite de la piece x 10, PAS_LU si le capteur est absent
  int16_t pc10;    // temperature de la piece x 10
  uint8_t barres;  // 1 = allumees, 0 = sur pile
};

struct Memoire {
  uint32_t magie;
  uint32_t dernierVu;      // derniere heure connue
  uint32_t decalage;       // ajoute a l'horloge si elle a recule pendant un redemarrage
  uint32_t dernierEnvoi;
  uint32_t essaiApres;     // pas d'essai avant cette heure
  uint32_t barresVues;     // derniere fois que les barres etaient allumees (ou demarrage)
  uint8_t dejaEnvoye;
  uint8_t echecs;
  uint8_t barresPrec;      // 2 = inconnu
  uint8_t offSignale;      // « barres eteintes depuis 24 h » deja envoye
  uint8_t faibleTentee;    // dernier message de pile faible deja tente
  uint8_t effondree;       // la pile a flanche pendant un envoi : plus de radio avant les barres
  uint8_t shtVu;           // un SHT40 a deja repondu : ne jamais prendre l'AHT20 de la piece pour lui
  uint32_t testDebut;      // debut du test d'installation
  uint8_t test;            // test d'installation : retours du courant qui enverront encore un message
  uint8_t testDu;          // le courant vient de revenir pendant le test : message a envoyer
  uint8_t testPile;        // message de test sur pile deja envoye depuis la derniere coupure
  uint16_t n;
  Lecture l[MAX_LECTURES];
};

// A appeler a chaque demarrage, avec l'heure brute de l'horloge. Efface tout si la memoire n'a
// pas survecu. Si seule l'horloge a recule, on garde les lectures et on la recale.
inline void memoirePrete(Memoire &m, uint32_t maintenant) {
  if (m.magie == MAGIE && m.n <= MAX_LECTURES) {
    if (maintenant + m.decalage < m.dernierVu) m.decalage = m.dernierVu - maintenant;
    return;
  }
  memset(&m, 0, sizeof(m));
  m.magie = MAGIE;
  m.barresPrec = 2;
  m.barresVues = maintenant;
  m.dernierVu = maintenant;
}

// Note l'etat des barres. Retourne true s'il faut prendre une lecture maintenant.
inline bool lectureDue(Memoire &m, uint32_t t, bool barres) {
  m.dernierVu = t;
  // Retour des barres : ne pas attendre la fin d'un long delai pris sur pile. Jamais envoye : tout
  // de suite. Sinon 30 min au plus, pour ne pas essayer a chaque bascule pendant une panne de reseau.
  if (barres && m.barresPrec != 1 && m.essaiApres > t) {
    if (!m.dejaEnvoye) m.essaiApres = 0;
    else if (m.essaiApres > t + HEURE_S / 2) m.essaiApres = t + HEURE_S / 2;
    m.echecs = 0;
  }
  // Test d'installation : la carte a quitte l'ordinateur ou le chargeur, et le courant revient.
  if (barres && m.barresPrec == 0 && m.test > 0 && t - m.barresVues >= COUPURE_TEST_S) m.testDu = 1;
  if (barres) m.testPile = 0;
  // barres eteintes : le compte part de la derniere fois qu'on les a vues allumees
  if (barres) { m.barresVues = t; m.faibleTentee = 0; m.effondree = 0; }
  bool due = m.n == 0 || m.barresPrec != (barres ? 1 : 0) || t - m.l[m.n - 1].t >= LECTURE_S;
  // apres un envoi, la memoire est vide mais l'etat reste connu : attendre l'heure suivante
  if (m.n == 0 && m.dejaEnvoye && m.barresPrec == (barres ? 1 : 0) && t - m.dernierEnvoi < LECTURE_S) due = false;
  m.barresPrec = barres ? 1 : 0;
  return due;
}

inline void ajouterLecture(Memoire &m, const Lecture &l) {
  if (m.n >= MAX_LECTURES) {  // pleine : on perd la plus ancienne
    memmove(&m.l[0], &m.l[1], sizeof(Lecture) * (MAX_LECTURES - 1));
    m.n = MAX_LECTURES - 1;
  }
  m.l[m.n++] = l;
}

inline void retirerLectures(Memoire &m, int k) {
  if (k >= m.n) { m.n = 0; return; }
  memmove(&m.l[0], &m.l[k], sizeof(Lecture) * (m.n - k));
  m.n -= k;
}

inline bool envoiDu(const Memoire &m, uint32_t t, bool barres, bool pileFaible) {
  if (t < m.essaiApres) return false;
  if (!barres && m.effondree) return false;
  if (!barres && pileFaible) return !m.faibleTentee;  // un seul dernier message, puis plus de radio
  if (!m.dejaEnvoye) return true;                     // mise sous tension
  if (barres && m.testDu) return true;                // test d'installation
  if (!barres && m.test > 0 && !m.testPile && t - m.barresVues >= TEST_PILE_S) return true;
  if (barres && m.offSignale) return true;            // retour a la normale
  if (!barres && !m.offSignale && t - m.barresVues >= BARRES_OFF_S) return true;
  if (barres && (t - m.dernierEnvoi >= BILAN_BARRES_S || m.n >= MAX_LECTURES - 20)) return true;
  return t - m.dernierEnvoi >= BILAN_MAX_S;
}

inline void noterSucces(Memoire &m, uint32_t t, bool barres) {
  m.dejaEnvoye = 1;
  m.dernierEnvoi = t;
  m.essaiApres = 0;
  m.echecs = 0;
  if (barres) m.offSignale = 0;
  else if (t - m.barresVues >= BARRES_OFF_S) m.offSignale = 1;
}

// Test d'installation, automatique. Il commence quand la carte demarre a neuf (branchee a
// l'ordinateur) et couvre les 3 coupures de courant suivantes : ordinateur -> chargeur -> piano, plus
// une marge (les coupures de moins de 10 min ne comptent pas). Chaque fois : un message sur pile apres 45 min, un autre des que le courant revient.
inline void commencerTest(Memoire &m, uint32_t t) { m.testDebut = t; m.test = RETOURS_TEST; m.testDu = 0; m.testPile = 0; }
inline void noterTest(Memoire &m, uint32_t t, bool barres) {  // apres un envoi reussi
  // Un envoi commence sur l'ordinateur et fini juste apres la coupure ne compte pas.
  if (!barres) { if (t - m.barresVues >= TEST_PILE_S) m.testPile = 1; return; }
  if (m.testDu && m.test > 0) m.test--;
  m.testDu = 0;
}

// Panne de reseau : sur pile, 1 h puis toutes les 4 h ; sur les barres, 30 min.
inline void reporterEssai(Memoire &m, uint32_t t, bool barres) {
  m.essaiApres = t + (barres ? HEURE_S / 2 : (m.echecs <= 1 ? HEURE_S : 4 * HEURE_S));
}

// Une seule fois par tentative.
inline void noterEchecEnvoi(Memoire &m, uint32_t t, bool barres) {
  if (m.echecs < 250) m.echecs++;
  reporterEssai(m, t, barres);
}
