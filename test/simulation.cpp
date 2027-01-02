// Simulation des regles : g++ -std=c++17 test/simulation.cpp -o /tmp/sim && /tmp/sim
#include <cassert>
#include <cstdio>
#include <functional>
#include <vector>
#include "../src/memoire.h"
struct Env { double h; bool barres; double off; int n; };
static std::vector<Env> sim(double heures, std::function<bool(double)> bar, std::function<bool(double)> reseau,
                            std::function<bool(double)> faible, int *essais = nullptr, int *maxN = nullptr) {
  static Memoire m; m.magie = 0; memoirePrete(m, 0);
  std::vector<Env> e; int k = 0, mx = 0;
  for (uint32_t t = 0; t < heures * 3600; t += 60) {
    double h = t / 3600.0; bool b = bar(h);
    memoirePrete(m, t);
    if (lectureDue(m, t, b)) ajouterLecture(m, {t, 420, 230, PAS_LU, PAS_LU, PAS_LU, 0, (uint8_t)b});
    if (m.n > mx) mx = m.n;
    if (envoiDu(m, t, b, faible(h))) {
      k++; if (!b && faible(h)) m.faibleTentee = 1;
      if (reseau(h)) { e.push_back({h, b, (t - m.barresVues) / 3600.0, m.n}); retirerLectures(m, m.n); noterSucces(m, t, b); }
      else { noterEchecEnvoi(m, t, b); reporterEssai(m, t, b); }  // comme session()
    }
  }
  if (essais) *essais = k; if (maxN) *maxN = mx;
  return e;
}
static void montre(const char *nom, const std::vector<Env> &e, int k) {
  printf("%s : %zu envois, %d essais\n", nom, e.size(), k);
  for (auto &x : e) printf("   %6.1f h  barres=%d  eteintes depuis %.1f h  lectures=%d\n", x.h, x.barres, x.off, x.n);
}
int main() {
  auto oui = [](double) { return true; }; auto non = [](double) { return false; };
  int k, mx;
  auto cyc = [](double h) { return (int)(h * 60) % 30 < 15; };
  auto a = sim(240, cyc, oui, non, &k, &mx); montre("temps doux, bascule aux 15 min, 10 jours", a, k);
  assert(a.size() <= 13 && mx < MAX_LECTURES); for (auto &x : a) assert(x.barres);
  auto hiver = [](double h) { double j = h - 24 * (int)(h / 24); return j < 4; };
  auto b = sim(240, hiver, oui, non, &k); montre("hiver, 20 h par jour sans barres", b, k);
  assert(b.size() <= 12); for (auto &x : b) assert(x.off < 24);
  auto deb = [](double h) { return h < 30.5 && (int)(h * 60) % 30 < 15; };
  auto c = sim(150, deb, oui, non, &k); montre("debranche a 30,25 h", c, k);
  bool vu = false; for (auto &x : c) if (x.off >= 24) { assert(x.h <= 54.4); vu = true; break; } assert(vu); assert(c.size() <= 8);
  auto ret = [](double h) { return h < 10 || h > 50; };
  auto d = sim(80, ret, oui, non, &k); montre("barres absentes de 10 h a 50 h", d, k);
  bool r = false; for (auto &x : d) if (x.barres && x.h >= 50 && x.h < 50.1) r = true; assert(r);
  auto panne = [](double h) { return h < 1 || h > 100; };
  auto e = sim(130, [](double h) { return h < 2; }, panne, non, &k, &mx); montre("reseau en panne de 1 h a 100 h, sur pile", e, k);
  assert(k < 28 && mx >= 95); 
  auto f = sim(300, [](double h) { return h < 2; }, oui, [](double h) { return h > 100; }, &k); montre("pile faible a 100 h", f, k);
  int apres = 0; for (auto &x : f) if (x.h > 100) apres++; assert(apres == 1);
  // un seul bilan rate sur pile : nouvel essai 1 h plus tard, sous les 26 h du serveur
  auto g = sim(40, [](double h) { return h < 2; }, [](double h) { return h < 23.9 || h > 24.5; }, non, &k); montre("bilan de 24 h rate une fois", g, k);
  assert(g[1].h < 25.1);
  // horloge qui recule : lectures gardees, heure recalee
  Memoire m; m.magie = 0; memoirePrete(m, 5000); lectureDue(m, 5000, true); ajouterLecture(m, {5000, 1, 1, 0, 0, 0, 0, 1}); m.dejaEnvoye = 1;
  memoirePrete(m, 10); assert(m.n == 1 && m.dejaEnvoye && 10 + m.decalage == 5000);
  memoirePrete(m, 20); assert(20 + m.decalage == 5010);
  // pile effondree pendant un envoi : plus de radio avant le retour des barres
  m.effondree = 1; lectureDue(m, 200000, false); assert(!envoiDu(m, 200000, false, false));
  lectureDue(m, 200100, true); assert(envoiDu(m, 200100, true, false));
  // pile posee d'abord, carte branchee ensuite : message des le branchement
  m.magie = 0; memoirePrete(m, 0); lectureDue(m, 0, false); noterEchecEnvoi(m, 0, false); assert(!envoiDu(m, 60, false, false));
  lectureDue(m, 120, true); assert(envoiDu(m, 120, true, false));
  // echecs sur pile, puis barres de retour : 30 min au plus
  noterSucces(m, 200, true); lectureDue(m, 300, false); m.offSignale = 1; noterEchecEnvoi(m, 300, false); noterEchecEnvoi(m, 300, false);
  lectureDue(m, 400, true); assert(envoiDu(m, 400 + 1800, true, false));
  float q; assert(temperatureBac(1650, q) && fabsf(q - 25) < .1f); assert(temperatureBac(2640, q) && q > 55 && q < 65); assert(!temperatureBac(5, q) && !temperatureBac(3290, q));
  // test d'installation : Mac 1 h, chargeur 5 h, pile 3 h, puis barres ; ensuite un bilan par jour
  {
    Memoire q; q.magie = 0; memoirePrete(q, 0); commencerTest(q, 0);
    std::vector<Env> v;
    auto src = [](double h) { return h < 1 || (h > 1.05 && h < 6) || (h > 9 && ((int)(h * 60) % 40) < 15); };
    for (uint32_t t = 0; t < 72 * 3600; t += 60) {
      double h = t / 3600.0; bool b = src(h);
      if (lectureDue(q, t, b)) ajouterLecture(q, {t, 420, 230, PAS_LU, PAS_LU, PAS_LU, 0, (uint8_t)b});
      if (envoiDu(q, t, b, false)) { v.push_back({h, b, 0, q.n}); retirerLectures(q, q.n); noterSucces(q, t, b); noterTest(q, t, b); }
    }
    montre("test d'installation", v, (int)v.size());
    bool pile = false, retour = false;
    for (auto &x : v) { if (!x.barres && x.h >= 6.7 && x.h < 6.9) pile = true; if (x.barres && x.h >= 9 && x.h < 9.7) retour = true; }
    assert(pile && retour && q.test == 0 && v.size() <= 9);
    // reseau absent pendant le test : nouvel essai 1 h plus tard, pas en boucle
    q.magie = 0; memoirePrete(q, 0); commencerTest(q, 0); lectureDue(q, 0, true); noterSucces(q, 0, true); noterTest(q, 0, true); assert(q.test == 3);
    lectureDue(q, 60, false); assert(!envoiDu(q, 1800, false, false) && envoiDu(q, 2760, false, false));
    noterEchecEnvoi(q, 2760, false); assert(!envoiDu(q, 2820, false, false) && envoiDu(q, 2760 + 3600, false, false));
    // envoi commence sur le Mac, fini 1 min apres la coupure : le message des 45 min part quand meme
    q.magie = 0; memoirePrete(q, 0); commencerTest(q, 0); lectureDue(q, 0, true); lectureDue(q, 60, false);
    noterSucces(q, 120, false); noterTest(q, 120, false); assert(envoiDu(q, 2760, false, false));
    noterSucces(q, 2800, false); noterTest(q, 2800, false); assert(!envoiDu(q, 6000, false, false));
    // faux contacts : le test n'est pas consomme
    q.magie = 0; memoirePrete(q, 0); commencerTest(q, 0); lectureDue(q, 0, true); noterSucces(q, 0, true); uint32_t x = 0;
    for (int i = 0; i < 6; i++) { lectureDue(q, x += 60, false); lectureDue(q, x += 60, true); assert(!envoiDu(q, x, true, false)); }
    assert(q.test == 3); lectureDue(q, x += 60, false); lectureDue(q, x += 700, true); assert(envoiDu(q, x, true, false));
  }
  // memoire au hasard : effacee
  memset(&m, 0xA5, sizeof m); memoirePrete(m, 7); assert(m.n == 0 && m.magie == MAGIE);
  puts("TOUT EST BON");
}
