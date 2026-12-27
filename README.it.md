<div align="center">

[🇬🇧 English](README.en.md) · [🇫🇷 Français](README.fr.md) · [🇨🇳 简体中文](README.zh.md) · [🇩🇪 Deutsch](README.de.md) · [🇪🇸 Español](README.es.md) · [🇮🇹 Italiano](README.it.md)

# GoldenBridge

**Sviluppato e mantenuto da Gabriel VIENNE e Arcadia Contributors**

Progetto sperimentale di patch macOS per Mac Intel non supportati, inclusi i modelli T1 e T2.

</div>

## Stato di Golden Gate

Il supporto ibrido per Golden Gate 27 è sperimentale e incompleto. Al momento il progetto non genera un installer Golden Gate avviabile o pronto per il flashing; anche le patch post-installazione non sono pronte. Non usare il payload sperimentale come installer e non inizializzare un disco per questa modalità. Consulta [HANDOFF_GOLDENGATE.md](HANDOFF_GOLDENGATE.md) per lo stato tecnico e le attività rimanenti.

Stato attuale di macOS 27 Golden Gate:
- Kernel ibrido Darwin 27.2.0 + T2 (`j214kap`) + APFS (`is_arv_enabled=0`) + cache dyld (`x86_64h`/`arm64e`): funzionali all'avvio.
- Emulazione in user-space `hao-runtime` (`arm64e` -> `x86_64`): **3/9 demoni critici validati fino a `main()`** (`launchd`, `xpcproxy`, `syslogd`), 6 demoni in risoluzione (`opendirectoryd`, `securityd`, `cfprefsd`, `distnoted`, `WindowServer`, `loginwindow` — ciclo di attraversamento delle classi `libobjc`).
- Stato: **Sperimentale** (non usare su un volume di produzione).

Le funzioni di patch e generazione EFI già disponibili in GoldenBridge per le versioni macOS supportate sono separate dal lavoro incompleto su Golden Gate. Il supporto hardware varia in base al modello di Mac. Esegui un backup prima di modificare il sistema o la configurazione di avvio.

## Installare GoldenBridge

Usa un pacchetto di rilascio solo quando è pubblicato dai responsabili del progetto. Verifica il checksum tramite [CHECKSUMS.md](CHECKSUMS.md). Questa copia dei sorgenti non include un installer Golden Gate convalidato.

## Lingue

L'interfaccia dell'app è disponibile in inglese, francese, cinese semplificato, tedesco, spagnolo e italiano. Scegli **Impostazioni → App → Lingua** e riavvia GoldenBridge per applicare la modifica. Questo README è disponibile nelle stesse sei lingue tramite i link sopra.

## Compilare dai sorgenti

Consulta [SOURCE.md](SOURCE.md) e [BUILD-FROM-SOURCE-STEP-BY-STEP.md](BUILD-FROM-SOURCE-STEP-BY-STEP.md).

## Licenza

Consulta [LICENSE.txt](LICENSE.txt) e [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
