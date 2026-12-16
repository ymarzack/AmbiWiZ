# AmbiWiZ — Objectifs et Spécifications

## 1. Objectifs du projet

**AmbiWiZ** est une application Windows native en **C++20** conçue pour synchroniser en temps réel la couleur et la luminosité d'une ampoule connectée **WiZ** (Wi-Fi local) avec le contenu affiché sur votre écran (jeux vidéo, films, navigation, bureau).

### Exigences principales
- **Performance et légèreté maximales** : exécutable Win32 autonome (compilé statiquement sans dépendance runtime externe), empreinte CPU/GPU quasi nulle pour pouvoir tourner en arrière-plan pendant les jeux (y compris en QHD/4K) et faible consommation mémoire (~12 Mo RAM).
- **100 % local et sans cloud** : communication directe sur le réseau local via le protocole UDP WiZ (port `38899`), sans serveur intermédiaire ni compte cloud requis à l'exécution.
- **Mémorisation et autonomie** : découverte automatique de l'ampoule sur le réseau local, mémorisation persistante par adresse MAC et reconnexion automatique au lancement, même si le routeur réattribue une nouvelle adresse IP via DHCP.
- **Rendu visuel adapté à une ampoule unique** : algorithme dédié permettant de faire ressortir une couleur ambiante cohérente, fluide et fidèle aux caractéristiques physiques des LEDs WiZ.

---

## 2. Spécifications fonctionnelles

### 2.1 Découverte, connexion et mémorisation de l'ampoule
- **Découverte réseau robuste** (`WizClient::discover`) :
  - Énumère les sous-réseaux IPv4 actifs (en ignorant les interfaces loopback et APIPA `169.254.0.0/16`).
  - **Phase 1 (Broadcast)** : envoie deux rafales combinées `registration` (`register: false`) + `getSystemConfig` vers chaque adresse de broadcast de sous-réseau et `255.255.255.255` sur le port UDP `38899`.
  - **Phase 2 (Secours unicast `/24`)** : si le broadcast ne renvoie aucune réponse (pare-feu Windows en profil *Public*, isolation Wi-Fi/CPL ou routeur filtrant le broadcast), balaie automatiquement les adresses `.1` à `.254` du sous-réseau en unicast.
- **Saisie manuelle d'IP** : permet de tester (`ping`) et enregistrer directement une adresse IP locale.
- **Reconnexion au lancement** (`WizClient::resolveSavedDevice`) : ping rapide (`250 ms`) sur la dernière IP connue ; si injoignable ou si l'IP a changé, rescanne le réseau et retrouve l'ampoule via son **adresse MAC mémorisée**.

### 2.2 Capture d'écran haute performance
- **Multi-écrans** : énumère tous les moniteurs connectés avec leur résolution et identifie l'écran principal (`[Principal]`). Mémorise l'identifiant matériel du moniteur (`monitorId` / `monitorName` + repli `monitorIndex`) entre les sessions et gère `WM_DISPLAYCHANGE` pour résister aux réordonnancements Windows. Changement d'écran possible à chaud sans couper la synchronisation.
- **Backend principal — DXGI Desktop Duplication** (`IDXGIOutputDuplication`) :
  - Filtre les trames où seul le curseur de la souris a bougé (`LastPresentTime == 0`).
  - Réduit l'image directement sur le GPU vers une texture `64×36` BGRA via un shader HLSL minimal (compilé une fois via `d3dcompiler_47.dll`), ne transférant que **9 Ko** par capture vers la RAM.
  - Utilise un **double-buffering asynchrone** (2 textures staging en ping-pong) pour éviter tout blocage du pipeline GPU.
  - Réinitialisation transparente en cas de changement de résolution ou d'accès perdu (`DXGI_ERROR_ACCESS_LOST`).
- **Backend de secours — GDI (`StretchBlt`)** : bascule automatiquement vers GDI si DXGI est indisponible (ex. session Bureau à distance).

### 2.3 Algorithmes d'extraction de couleur et lissage
- **Mode `Dominante vive` (par défaut)** :
  - Ignore les pixels quasi noirs (`V < 0.08`, ex. barres noires de films) pour l'estimation chromatique.
  - Construit un histogramme de teintes HSV sur **36 secteurs (10° chacun)** pondéré par $S \times \sqrt{V}$, avec sélection du pic incluant ses voisins immédiats (±1 secteur) pour plus de stabilité.
  - Calcule le ratio de surface réellement colorée : sur les scènes majoritairement blanches/grises (bureautique), conserve un rendu blanc neutre propre ; sur les scènes colorées, bascule progressivement vers la teinte dominante.
  - Applique une correction **gamma LED** (jusqu'à `2.0` selon la chromaticité) afin de compenser la réponse linéaire des LEDs WiZ et éviter des couleurs pastel/délavées.
- **Mode `Moyenne globale`** : moyenne pondérée des pixels non noirs, plus douce et neutre.
- **Normalisation et luminosité (`dimming`)** : normalise les canaux RGB et mappe la luminance moyenne de l'écran (`avgV ^ (0.7 / midBrightness)`) entre `minDimming` (`10 %` min matériel WiZ) et `maxDimming` (`100 %`), permettant d'ajuster les tons moyens (`25 % – 250 %`) sans altérer les bornes min/max.
- **Lissage temporel (`ColorSmoother`)** :
  - Moyenne mobile exponentielle (EMA) indépendante de la fréquence d'envoi (`smoothing` de `0 %` à `95 %`).
  - *Deadband* (`threshold = 3`) : n'émet aucun paquet UDP lorsque la couleur et la luminosité restent stables (`0 pkt/s` au repos).

### 2.4 Cadence et gestion des états particuliers
- **Fréquence d'envoi** : réglable de **1 à 20 Hz** (`12 Hz` par défaut, intervalle de ~83 ms) pour rester dans la plage sûre des microcontrôleurs Wi-Fi WiZ sans saturer le réseau ni l'ampoule.
- **Écran noir** (`avgV < 0.03`) :
  - *Option décochée (défaut)* : bascule l'ampoule sur son canal blanc dédié (`temp: 3000 K`) à `minDimming` afin d'éviter toute dérive colorée (violette) des LEDs RGB à très faible intensité.
  - *Option cochée (« Éteindre sur écran noir »)* : éteint l'ampoule (`setState: false`) et la rallume automatiquement dès que l'écran s'éclaire.
- **Restauration à l'arrêt** : capture l'état initial de l'ampoule (`getPilot`) au démarrage de la synchronisation et le restaure à l'arrêt ou à la fermeture (si activé).

### 2.5 Calibration colorimétrique
- **LEDs blanches dédiées sur écrans clairs** (activé par défaut) : sur les scènes neutres/blanches, pilote les LEDs blanches natives (`setPilot` avec `temp` réglable de **2700 K à 6500 K**, défaut `4200 K`) au lieu du mélange RGB.
- **Balance des blancs RGB (`0 % – 100 %`)** : 3 curseurs (`Gain Rouge`, `Gain Vert`, `Gain Bleu`) avec préréglages intégrés :
  - *Standard* (`100 / 100 / 100`)
  - *Philips WiZ — Blanc neutre* (`100 / 85 / 55`)
  - *Chaud / Cinéma* (`100 / 70 / 30`)
  - *Personnalisé*

### 2.6 Interface utilisateur et zone de notification
- Interface Win32 native compacte (`Segoe UI`, prise en charge DPI *Per-Monitor v2*) avec :
  - Sélection/scan de l'ampoule et statut de connexion.
  - Sélecteur d'écran, bouton *Démarrer / Arrêter*, pastille d'aperçu temps réel (couleur, `RGB` / `LEDs blanches`, luminosité %, backend `DXGI`/`GDI`, `pkt/s`).
  - Réglages en direct pris en compte immédiatement même sur image fixe.
- **Zone de notification (*System Tray*)** : réduction discrète avec menu contextuel (*Démarrer/Arrêter la synchro*, *Afficher AmbiWiZ*, *Quitter*).
- **Instance unique** : mutex nommé `Local\AmbiWiZ_SingleInstance` ramenant la fenêtre existante au premier plan en cas de double lancement.

---

## 3. Architecture technique

```text
AmbiWiZ/
├── CMakeLists.txt               # Configuration C++20, cible Win32 + core statique + tests
├── resources/
│   ├── app.manifest             # Common Controls v6 + DPI Awareness PerMonitorV2
│   └── app.rc                   # Ressources Win32
├── src/
│   ├── main.cpp                 # Point d'entrée WinMain, instance unique, Winsock2
│   ├── app/
│   │   ├── Config.h / .cpp      # Chargement/sauvegarde INI (%APPDATA%\AmbiWiZ\config.ini)
│   ├── wiz/
│   │   ├── WizDevice.h          # Structures WizDevice et WizPilotState
│   │   └── WizClient.h / .cpp   # Client UDP port 38899 (découverte, ping, pilotage)
│   ├── capture/
│   │   └── ScreenCapture.h / .cpp # Capture DXGI (shader 64x36 + double-buffering) & fallback GDI
│   ├── color/
│   │   └── ColorAnalyzer.h / .cpp # Extraction DominantVibrant/GlobalAverage + ColorSmoother
│   ├── sync/
│   │   └── SyncEngine.h / .cpp  # Thread temps réel capture -> analyse -> lissage -> UDP
│   └── ui/
│       ├── MainWindow.h / .cpp  # Fenêtre Win32 principale, aperçu temps réel, contrôles
│       └── TrayIcon.h / .cpp    # Icône et menu contextuel dans la zone de notification
└── tests/
    └── test_core.cpp            # Tests unitaires (couleurs, lissage, protocole WiZ, config)
```

---

## 4. Protocole WiZ local utilisé (UDP `38899`)

| Opération | Méthode JSON | Détails |
| :--- | :--- | :--- |
| Découverte (réveil) | `registration` | `{"method":"registration","params":{"phoneMac":"aaaaaaaaaaaa","register":false,"phoneIp":"<IP>","id":"1"}}` |
| Infos matériel / Ping | `getSystemConfig` | Retourne `mac`, `moduleName`, `fwVersion` |
| Lecture état initial | `getPilot` | Retourne `state`, `r`, `g`, `b`, `dimming`, `temp`, `sceneId` |
| Couleur RGB | `setPilot` | `{"method":"setPilot","params":{"state":true,"r":R,"g":G,"b":B,"dimming":D}}` (`D` dans `10..100`) |
| Blanc LEDs dédiées | `setPilot` | `{"method":"setPilot","params":{"state":true,"temp":T,"dimming":D}}` (`T` dans `2200..6500`) |
| Allumage / Extinction | `setState` | `{"method":"setState","params":{"state":true/false}}` |

---

## 5. Persistance (`%APPDATA%\AmbiWiZ\config.ini`)

| Clé | Défaut | Plage / Valeurs |
| :--- | :--- | :--- |
| `bulbMac`, `bulbIp`, `bulbModule` | vide | Identité de l'ampoule mémorisée |
| `frequencyHz` | `12` | `1 .. 20` |
| `smoothing` | `0.65` | `0.00 .. 0.95` |
| `saturationBoost` | `1.25` | `0.00 .. 2.00` |
| `minDimming` | `10` | `10 .. 100` |
| `maxDimming` | `100` | `10 .. 100` |
| `midBrightness` | `1.00` | `0.25 .. 2.50` |
| `monitorIndex` | `0` | `>= 0` (repli) |
| `monitorId`, `monitorName` | vide | Identifiant matériel et nom d'affichage Windows mémorisés |
| `colorMode` | `0` | `0` (`DominantVibrant`), `1` (`GlobalAverage`) |
| `restoreOnStop` | `1` | `0` / `1` |
| `turnOffOnBlack` | `0` | `0` / `1` |
| `minimizeToTray` | `1` | `0` / `1` |
| `gainR`, `gainG`, `gainB` | `1.00` | `0.00 .. 1.00` |
| `useWhiteLedOnNeutral` | `1` | `0` / `1` |
| `whiteTempK` | `4200` | `2700 .. 6500` |

---

## 6. Compilation et vérification

Prérequis : CMake ≥ 3.20, Ninja, compilateur C++20 (MinGW-w64 UCRT ou MSVC) avec SDK Windows / DirectX 11.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- Exécutable généré : `build\AmbiWiZ.exe`
- Suite de tests : `build\ambiwiz_tests.exe` (`core_tests`)
