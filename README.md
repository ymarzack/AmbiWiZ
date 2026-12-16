# AmbiWiZ

**AmbiWiZ** transforme une ampoule connectée **WiZ** en éclairage d'ambiance dynamique synchronisé en temps réel avec l'écran de votre PC Windows (effet *Ambilight* pour jeux vidéo, films et bureautique).

---

## Pourquoi utiliser AmbiWiZ ?

- **Immersion immédiate sans matériel coûteux** : profitez d'un éclairage réactif derrière votre écran avec une simple ampoule WiZ, sans boîtier de capture HDMI ni ruban LED dédié.
- **100 % local et sans cloud** : dialogue directement avec votre ampoule sur le réseau local (protocole UDP WiZ), sans compte, sans serveur intermédiaire et sans latence cloud.
- **Zéro dépendance** : un seul exécutable Win32 autonome compilé statiquement (aucun Python, Node.js, .NET ou runtime externe à installer).
- **Conçu pour le rendu sur une ampoule unique** :
  - Modes d'extraction **Dominante vive** (ignore les bandes noires de films et met en valeur la couleur marquante) ou **Moyenne globale**.
  - Bascule automatique sur les **LEDs blanches dédiées** lors des scènes claires/bureautiques (température réglable) et balance des blancs RGB personnalisable.
  - **Restauration automatique** de l'état précédent de l'ampoule à l'arrêt, gestion de l'écran noir et réduction discrète dans la zone de notification (*System Tray*).
- **Plug & Play** : détection automatique sur le réseau local (broadcast + secours unicast), mémorisation par adresse MAC (résiste aux changements d'IP DHCP) et support multi-écrans.

---

## Performances et empreinte mémoire

AmbiWiZ est écrit en **C++20 natif** avec une architecture pensée pour tourner en arrière-plan pendant vos jeux (y compris en QHD/4K) sans impact perceptible :

- **Mémoire très légère** : **~12 Mo de RAM** en fonctionnement.
- **Capture GPU ultra-efficace** : utilise **DXGI Desktop Duplication** avec un shader HLSL minimal qui réduit l'image directement sur le GPU en `64×36` — seulement **9 Ko** transférés vers la RAM par capture, avec double-buffering asynchrone et filtrage des trames immobiles (curseur seul). *(Bascule automatique sur GDI si DXGI est indisponible.)*
- **Trafic réseau maîtrisé** : cadence réglable de **1 à 20 Hz** (`12 Hz` par défaut) et *deadband* intégré (**0 paquet/s** envoyé lorsque l'image reste stable).

---

## Setup nécessaire

### Prérequis matériels et réseau
1. Un ordinateur sous **Windows 10 ou Windows 11**.
2. Une ampoule connectée **WiZ** déjà appairée et connectée à votre **réseau local**.
3. Le PC et l'ampoule doivent se trouver sur le **même réseau local** (le PC peut être relié en Ethernet ou en Wi-Fi).
4. Communication **UDP sur le port `38899`** autorisée sur le réseau local *(si votre routeur ou pare-feu Windows bloque le broadcast, AmbiWiZ lance automatiquement un balayage unicast, ou vous permet de saisir directement l'IP locale de l'ampoule)*.

### Lancement rapide
1. Téléchargez `AmbiWiZ.exe` depuis les *Releases* GitHub (ou compilez-le ci-dessous).
2. Lancez `AmbiWiZ.exe` : l'application scanne automatiquement votre réseau pour détecter votre ampoule WiZ.
3. Sélectionnez l'écran à capturer puis cliquez sur **Démarrer**.

*(Les réglages sont sauvegardés automatiquement dans `%APPDATA%\AmbiWiZ\config.ini`.)*

---

## Limitations actuelles

- **1 seule ampoule gérée pour le moment** : il n'est pas encore possible de synchroniser plusieurs ampoules simultanément ni de découper l'écran en plusieurs zones.
- **Ordinateur uniquement (Windows)** : aucune prise en charge des téléviseurs (Android TV, webOS, Tizen, etc.) ni des consoles/boîtiers TV sans passer par l'écran du PC.
- **Écosystème WiZ uniquement** : fonctionne exclusivement avec les ampoules compatibles avec le protocole local UDP WiZ.

---

## Compilation depuis les sources

**Prérequis :** CMake ≥ 3.20, Ninja, compilateur C++20 (MinGW-w64 UCRT ou MSVC) avec le SDK Windows / DirectX 11.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- Exécutable généré : `build\AmbiWiZ.exe`
- Tests unitaires : `build\ambiwiz_tests.exe`

Pour plus de détails techniques sur l'architecture et les algorithmes, voir [SPECIFICATIONS.md](SPECIFICATIONS.md).
