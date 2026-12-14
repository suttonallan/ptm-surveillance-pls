# PTM - Surveillance des systèmes Dampp-Chaser (pilote)

Carte LilyGO T-SIM7080G-S3 + SIM Telnyx (LTE-M) + capteur SHT40.

- `src/main.cpp` : programme de test (modem, SIM, réseau, capteur).
- `site/` : page d'installation en un clic (ESP Web Tools), publiée par GitHub Pages.
- À chaque envoi sur `main`, GitHub Actions compile et republie la page.

Branchements du capteur SHT40 : VIN→DC1 (3,3 V), GND→GND, SDA→IO21, SCL→IO47.
Smart Bar (à venir) : IO1 à travers 1,1 MΩ, masse sur GND.
Note : IO21 et IO47 sont libres tant qu'aucune caméra n'est branchée.
