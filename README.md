# PTM - Surveillance des systèmes Dampp-Chaser (pilote)

Carte LilyGO T-SIM7080G-S3 + SIM Telnyx (LTE-M) + capteur SHT40.

- `src/main.cpp` : programme de test (modem, SIM, réseau, capteur).
- `site/` : page d'installation en un clic (ESP Web Tools), publiée par GitHub Pages.
- À chaque envoi sur `main`, GitHub Actions compile et republie la page.

Branchements du capteur SHT40 : VIN→DC1 (3,3 V), GND→GND, SDA→IO21, SCL→IO47.
Smart Bar : abandonnée (14 déc. 2026). Le signal est trop faible pour être lu ; le manque d'eau se détecte par l'humidité du piano, par plus de 26 h de silence et, à venir, par la sonde sur la chauffe du bac et, plus tard, par le ralentissement du rythme des messages.
Note : IO21 et IO47 sont libres tant qu'aucune caméra n'est branchée.


## Pile 18650 (pilote-4, 19 déc. 2026)
Chaque message indique `barres` (1 = courant de la prise des barres, 0 = sur la pile, donc humidification en cours) et `pile_mv` (tension de la pile). Au changement de source, la carte envoie aussitôt. Installer pilote-4 AVANT de mettre la pile.
