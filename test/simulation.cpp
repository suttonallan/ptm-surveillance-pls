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
    if (lectureDue(m, t, b)) ajouterLecture(m, t, 420, 230, b);
    if (m.n > mx) mx = m.n;
    if (envoiDu(m, t, b, faible(h))) {
      k++; if (!b && faible(h)) m.faibleTentee = 1;
      if (reseau(h)) { e.push_back({h, b, (t - m.barresVues) / 3600.0, m.n}); retirerLectures(m, m.n); noterSucces(m, t, b); }
      else noterEchecEnvoi(m, t, b);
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
  // horloge repartie a zero : on recommence proprement
  Memoire m; m.magie = 0; memoirePrete(m, 5000); lectureDue(m, 5000, true); m.n = 3; memoirePrete(m, 10); assert(m.n == 0 && !m.dejaEnvoye);
  puts("TOUT EST BON");
}
