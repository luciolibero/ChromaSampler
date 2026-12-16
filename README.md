# ChromaSampler (VST3 / AU / Standalone)

**CQLab** · [Supporta il progetto su Ko-fi](https://ko-fi.com/lucio54341)

Plugin campionatore cromatico multi-zona polifonico sviluppato in **C++20** con **JUCE 8** e **CMake**, progettato per **macOS (AU + VST3 + Standalone)**, **Windows (VST3 + Standalone)** e **Linux (VST3 + Standalone)**, con versione **Standalone Web offline**.

## Funzionalità principali

- **Routing MIDI Multi-Zona & Multi-Dispositivo (`MIDI IN` / `MIDI OUT` / `PANIC`)**:
  - **3 modalità per ogni singola zona (`MODE`)**: **`Solo Audio`** (campione interno), **`Solo MIDI`** (pilota solo hardware/synth esterni nell'intervallo `LOW–HIGH`, senza caricare campioni) e **`Audio + MIDI`** (suona in layer campione interno + synth esterno).
  - **Porta MIDI OUT globale + override per zona (`PORT`) e Canale dedicato (`CH 1–16`)**: pilota uno o più synth/expander USB contemporaneamente su zone diverse; se uno strumento salvato in un `.chromaset` non è collegato, la zona effettua automaticamente il fallback alla porta MIDI OUT globale.
  - **Trasposizione (`TRANSP`: `-36/+36` semitoni, ±3 ottave) e Program Change (`PC`: `Off` o `0–127`)**: inviato automaticamente al caricamento del Set e richiamabile al volo con **`Send PC`**.
  - **Sicurezza Live**: velocity originale (`1–127`), inoltro deduplicato di Sustain (`CC64`), Pitch Bend e Mod Wheel (`CC1`), tracking anti-note incastrate su cambi live e pulsante **`PANIC`** (silenzia subito audio e invia `Sustain Off` + `All Notes Off` su tutte le porte MIDI OUT).
- **Indicatore di Memoria Satura (`RAM` Meter)**:
  - Barra live in tempo reale della memoria RAM occupata dai campioni audio rispetto al budget consigliato (`512 MB` desktop, `256 MB` mobile in Standalone Web), con 3 stati visivi: **verde** normale (`< 70%`), **ambra `RAM ALTA`** (`>= 70%`) e **rosso lampeggiante `MEMORIA SATURA!`** (`>= 90%`).
- **Salvataggio, Richiamo Set (`.chromaset`) e Reset `Default`**:
  - Pulsanti **Save Set** / **Load Set** per salvare e richiamare in qualsiasi momento l'intero schema multi-zona (tutte le zone, intervalli `LOW–HIGH`, `Root`, `In/Out`, `Loop`, `Reverse`, `ADSR`, `Filtro LP/HP`, `Velocity`, **routing MIDI OUT per zona** e campioni audio incorporati in WAV Base64 — **100% compatibile tra plugin C++ VST3/AU e Standalone HTML**).
  - Pulsante **`Default`** (con finestra di conferma) per riportare in un click tutte le impostazioni, i filtri LP/HP, l'ADSR, la velocity, le zone e il routing MIDI ai valori predefiniti di fabbrica.
- **Multi-Zone Key Mapping (Split & Layer fino a 16 zone)**:
  - Carica più campioni audio in zone separate, ciascuna con il proprio intervallo di note **`LOW – HIGH`**, **`Root Note`**, **`Tune`**, **`Volume`**, **`In/Out`**, **`Loop + Crossfade`** e **`Reverse`**.
  - Barra **Keyzone interattiva** sopra la tastiera MIDI (`C0–C7` su plugin/app nativa, `C0–C6` estendibile con `-8va/+8va` su Standalone Web) con colori distinti per zona e bordi sinistro/destro trascinabili per impostare gli intervalli a vista (supporta sia tastiera divisa in split sia layer sovrapposti).
- **Caricamento campioni audio**: supporta **WAV, AIFF, FLAC, MP3 e OGG** tramite drag & drop diretto sulla forma d'onda oppure tramite pulsante **Load Sample**.
- **Versione Standalone Web offline**: `StandaloneWeb/ChromaSampler-standalone.html` (Web Audio + Web MIDI, zero installazione).
- **Editing In / Out interattivo con Zoom e Scroll**:
  - Forma d'onda ad alta risoluzione con **zoom fino a 64x** (rotella mouse ancorata al cursore, pulsanti `+ / - / Fit`, doppio click per reset) e **pan/scroll** (trascinamento, `Shift + Wheel` o minimap scrollbar inferiore).
  - Maniglie **IN** e **OUT** trascinabili direttamente sulla forma d'onda (`Shift + Drag` per regolazione fine) e sincronizzate con le manopole DAW.
  - Micro-fade automatico sui bordi in modalità one-shot (~1.5 ms) per evitare click su tagli netti.
- **Loop con Crossfade & Reverse**:
  - **LOOP**: riproduzione continua tra `IN` e `OUT` con **crossfade equal-power** regolabile (`0% – 45%`) e indicatore visivo della zona di crossfade direttamente sulla forma d'onda.
  - **REV (Reverse)**: riproduzione al contrario da `OUT` verso `IN`, compatibile sia in one-shot sia in loop con crossfade.
- **Inviluppo ADSR completo**:
  - Controlli **Attack, Decay, Sustain, Release** con grafico live dell'inviluppo.
  - Aggiornamento in tempo reale anche durante note tenute.
- **Doppio Filtro indipendente per voce — LP Filter & HP Filter (TPT SVF in serie)**:
  - **LP Filter** (Low-Pass) e **HP Filter** (High-Pass) separati e utilizzabili anche contemporaneamente (effetto Band-Pass risonante), ciascuno con pulsante **ON/OFF**, **Cutoff** (`20 Hz – 20 kHz`), **Resonance (Q)** e grafico live dedicato della curva di risposta in frequenza.
- **Editing della Velocity**:
  - **Sensitivity** (`0% – 100%`): controlla quanto la velocity MIDI influisce sul volume.
  - **Curve** (`Soft` / `Linear` / `Hard`): modella la curva di risposta della velocity con visualizzazione grafica in tempo reale e indicatore animato dell'ultima nota suonata.
- **Motore audio cromatico polifonico (16 voci)**:
  - Interpolazione cubica **Catmull-Rom** per pitch-shifting pulito su tutta la tastiera.
  - Controlli di **Root Note** (es. `C3`), **Tune** (±24 semitoni, ±2 ottave), **Output Gain** e meter stereo L/R.
  - Supporto **Sustain Pedal (CC64)**, **Pitch Bend (±2 semitoni)** e tastiera MIDI integrata nell'interfaccia.
  - Salvataggio automatico dei parametri e del percorso del campione nello stato della DAW.

---

## Struttura del progetto

```text
ChromaSampler/
├── CMakeLists.txt                  # Build cross-platform (macOS AU/VST3, Windows/Linux VST3)
├── .github/workflows/build.yml     # CI per build macOS (Universal arm64+x86_64) e Windows
├── Source/
│   ├── DSP/
│   │   ├── SampleBufferData.h      # Buffer immutabile thread-safe
│   │   ├── SamplerParameters.h     # Layout APVTS (con version hint AU) e curva velocity
│   │   ├── SamplerEngine.h/.cpp    # Motore polifonico, Catmull-Rom, In/Out, Loop+Xfade, Reverse, SVF, ADSR
│   ├── UI/
│   │   ├── SamplerLookAndFeel.h    # Tema dark studio e knob rotativi custom
│   │   ├── WaveformDisplay.h/.cpp  # Forma d'onda zoomabile, minimap scroll, maniglie IN/OUT, playhead, drag & drop
│   │   ├── EnvelopePreview.h       # Grafico live ADSR
│   │   ├── FilterPreview.h         # Grafico live risposta in frequenza LP/HP
│   │   └── VelocityCurveDisplay.h  # Grafico live curva Velocity + indicatore hit MIDI
│   ├── PluginProcessor.h/.cpp      # AudioProcessor, caricamento file e salvataggio stato DAW
│   └── PluginEditor.h/.cpp         # Interfaccia completa del plugin (4 sezioni + tastiera MIDI)
└── Tests/
    └── SamplerEngineTests.cpp      # Suite di test automatici DSP e persistenza stato
```

---

## Compilazione

CMake scarica automaticamente **JUCE 8.0.9** tramite `FetchContent` (oppure puoi passare `-DJUCE_PATH=/percorso/a/JUCE` se hai già JUCE in locale).

### macOS (AU + VST3 + Standalone)

Prerequisiti: Xcode Command Line Tools (`xcode-select --install`) e CMake (`brew install cmake ninja`).

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

Per creare un binario **Universal (Apple Silicon + Intel)**:

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --parallel
```

I plugin generati si trovano in:
- **AU**: `build/ChromaSampler_artefacts/Release/AU/ChromaSampler.component` -> copia in `~/Library/Audio/Plug-Ins/Components/`
- **VST3**: `build/ChromaSampler_artefacts/Release/VST3/ChromaSampler.vst3` -> copia in `~/Library/Audio/Plug-Ins/VST3/`
- **Standalone**: `build/ChromaSampler_artefacts/Release/Standalone/ChromaSampler.app`

*(Puoi anche abilitare la copia automatica aggiungendo `-DCHROMA_COPY_PLUGIN_AFTER_BUILD=ON` al comando `cmake`.)*

Per validare l'Audio Unit su macOS con `auval`:
```bash
auval -v aumu Chsm Chrm
```

### Windows (VST3 + Standalone)

Prerequisiti: Visual Studio 2022 (con workload *Desktop development with C++*) e CMake.

```powershell
cmake -B build -A x64
cmake --build build --config Release --parallel
```

I plugin generati si trovano in:
- **VST3**: `build\ChromaSampler_artefacts\Release\VST3\ChromaSampler.vst3` -> copia in `C:\Program Files\Common Files\VST3\`
- **Standalone**: `build\ChromaSampler_artefacts\Release\Standalone\ChromaSampler.exe`

### Linux (VST3 + Standalone + Test)

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

---

## Supporta il progetto

Se **ChromaSampler (CQLab)** ti è utile, puoi supportarne lo sviluppo su Ko-fi:

- **Ko-fi**: https://ko-fi.com/lucio54341
