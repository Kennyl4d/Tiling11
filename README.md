<p align="center"><img width="112" height="112" alt="Tiling11" src="assets/tiling11.png" /></p>

<h1 align="center">Tiling11</h1>

<p align="center">Tiling automatico delle finestre per Windows 11, leggero e senza fronzoli.</p>

<p align="center">
<a href="../../actions/workflows/build.yml"><img alt="Build" src="https://github.com/Kennyl4d/Tiling11/actions/workflows/build.yml/badge.svg?branch=main"></a>
</p>

Tiling11 ordina da solo le finestre quando le apri, le chiudi, le riduci a icona o le sposti. Non aggiunge barre, dock o pannelli sopra le finestre e non cerca di imitare gli ambienti desktop tiling di Linux: fa solo il tiling automatico.

## Funzionalità

- **Tiling automatico** su ogni monitor, con cinque disposizioni: Spirale, Area principale e pila, Colonne, Righe, Griglia.
- **Animazioni fluide** sincronizzate con la frequenza del monitor (durata regolabile o disattivabili).
- **Distanza tra le finestre e margini dello schermo** regolabili, scalati automaticamente con il ridimensionamento dello schermo (100%, 125%, 150%…).
- **Scambio delle finestre trascinandole**: rilascia una finestra sopra un'altra per scambiarle. Ridimensionando la finestra principale cambia la dimensione dell'area principale.
- **Barra delle applicazioni**: compatibile con tutte le impostazioni standard di Windows 11.
  - Con **"Nascondi automaticamente la barra delle applicazioni"** resta libera una sottile striscia sul bordo (2 px, regolabile): la barra compare normalmente quando porti il puntatore in basso e si apre sopra le finestre, non sotto.
  - Con la barra sempre visibile, di **dimensione predefinita o piccola**, le finestre si fermano esattamente sopra la barra: lo spazio viene letto da Windows, quindi ogni cambio di impostazione viene applicato subito.
  - Tiling11 non cambia mai l'ordine di sovrapposizione (z-order) delle finestre e non le rende mai "sempre in primo piano".
- **Giochi**: il tiling si sospende quando un gioco, un video o una presentazione è a schermo intero. I giochi in finestra vengono riconosciuti (database dei giochi di Xbox Game Bar, cartelle di Steam, Epic, GOG, Xbox, EA, Ubisoft e motori come Unity e Unreal) e non vengono mai spostati; mentre un gioco è in primo piano Tiling11 non fa nulla.
- **App escluse**: scegli i programmi da non ordinare mai.
- **Finestre libere automatiche**: finestre di dialogo, finestre non ridimensionabili, popup, finestre "sempre in primo piano" e app in esecuzione come amministratore restano libere.
- **Desktop virtuali**: ogni desktop viene ordinato separatamente e l'ordine delle finestre si conserva quando cambi desktop.
- **Aggiornamenti automatici**: Tiling11 controlla GitHub una volta al giorno e si aggiorna da solo in background, senza aprire l'installer (disattivabile). Dalla pagina Informazioni puoi anche cercare e installare gli aggiornamenti con un clic. Il file scaricato viene verificato con il checksum SHA-256 pubblicato nella release.
- **Lingua automatica**: segue la lingua di Windows. Lingue supportate (le stesse di CoverPrint): inglese, italiano, ceco, tedesco, spagnolo, francese, giapponese, coreano, polacco, portoghese (Brasile), russo, turco, cinese semplificato e cinese tradizionale. Se la lingua di sistema non è tra queste viene usato l'inglese.

## Leggerezza

Tiling11 è diviso in due programmi:

| Componente | Tecnologia | Quando è in esecuzione | Memoria |
|---|---|---|---|
| `Tiling11.exe` (motore) | C++ nativo / Win32 | sempre | pochi MB |
| `Tiling11.Settings.exe` (impostazioni) | WinUI 3 | solo mentre la finestra delle impostazioni è aperta | si chiude del tutto quando chiudi la finestra |

Il motore non usa timer di polling: si attiva solo quando Windows segnala un evento (finestra aperta, chiusa, spostata…), quindi a riposo non consuma CPU. Le animazioni girano su un thread che dorme finché non c'è qualcosa da muovere. La CI misura la memoria del motore a ogni build e fallisce se supera i 50 MB.

## Installazione

1. Scarica `Tiling11-x.y.z-Setup.exe` dalla pagina [Releases](../../releases/latest).
2. Avvialo: l'installazione è per l'utente corrente e non chiede i permessi di amministratore.
3. Al primo avvio si aprono le impostazioni. Tiling11 parte con Windows (disattivabile).

È disponibile anche una versione portatile (`Tiling11-x.y.z-Portable.zip`).

**Requisiti:** Windows 11 a 64 bit.

## Uso

- **Icona nell'area di notifica**: clic per aprire le impostazioni, clic destro per *Riordina le finestre ora*, *Sospendi il tiling* ed *Esci*.
- **Impostazioni**: avvia di nuovo Tiling11 dal menu Start (funziona anche se hai nascosto l'icona).
- Le modifiche nelle impostazioni si applicano subito, senza pulsante Salva.

Le impostazioni sono salvate in `%APPDATA%\Tiling11\settings.ini`.

## Compilazione

La CI ([build.yml](.github/workflows/build.yml)) compila tutto su Windows e pubblica una release ogni volta che cambia il file `VERSION`.

Requisiti: Visual Studio 2022 (C++ desktop), .NET SDK 10, Python 3, Inno Setup 6.

```bat
python tools\generate.py
cd engine && rc /fo ..\engine.res engine.rc && cd ..
mkdir out
cl /std:c++17 /O1 /MT /EHsc /utf-8 /Fe:out\Tiling11.exe engine\*.cpp engine.res /link /MANIFEST:NO /SUBSYSTEM:WINDOWS user32.lib shell32.lib dwmapi.lib winhttp.lib advapi32.lib shcore.lib gdi32.lib ole32.lib comctl32.lib uuid.lib
dotnet publish settings\Tiling11.Settings.csproj -c Release -r win-x64 -p:Platform=x64 -o out\settings
ISCC /DAppVersion=1.0.0 installer\Tiling11.iss
```

- Le traduzioni si modificano in [i18n/translations.json](i18n/translations.json); `tools/generate.py` genera i file per il motore e per le impostazioni e controlla che ogni lingua abbia tutte le stringhe.
- Per pubblicare una nuova versione: aggiorna `VERSION`, esegui `python tools/generate.py` e fai il push su `main`.

## Licenza

GNU General Public License, solo versione 3 (GPL-3.0-only). Vedi [LICENSE](LICENSE).

## Autore

**KENNY**
