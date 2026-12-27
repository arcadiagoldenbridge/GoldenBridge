<div align="center">

[🇬🇧 English](README.en.md) · [🇫🇷 Français](README.fr.md) · [🇨🇳 简体中文](README.zh.md) · [🇩🇪 Deutsch](README.de.md) · [🇪🇸 Español](README.es.md) · [🇮🇹 Italiano](README.it.md)

# GoldenBridge

**Entwickelt und gepflegt von Gabriel VIENNE und Arcadia Contributors**

Experimentelles macOS-Patcherprojekt für nicht unterstützte Intel-Macs, einschließlich T1- und T2-Modellen.

</div>

## Status von Golden Gate

Die hybride Unterstützung für Golden Gate 27 ist experimentell und unvollständig. Das Projekt erstellt derzeit keinen startfähigen oder flashbaren Golden-Gate-Installer; auch die Patches nach der Installation sind noch nicht bereit. Verwenden Sie das experimentelle Payload nicht als Installer und löschen Sie für diesen Modus kein Laufwerk. Den technischen Stand und die offenen Arbeiten finden Sie in [HANDOFF_GOLDENGATE.md](HANDOFF_GOLDENGATE.md).

Aktueller Stand von macOS 27 Golden Gate:
- Hybrid-Kernel Darwin 27.2.0 + T2 (`j214kap`) + APFS (`is_arv_enabled=0`) + dyld-Caches (`x86_64h`/`arm64e`): beim Boot funktionsfähig.
- User-Space-Emulation `hao-runtime` (`arm64e` -> `x86_64`): **3/9 kritische Daemons bis `main()` validiert** (`launchd`, `xpcproxy`, `syslogd`), 6 Daemons in Bearbeitung (`opendirectoryd`, `securityd`, `cfprefsd`, `distnoted`, `WindowServer`, `loginwindow` — `libobjc`-Klassenliste-Durchlaufzyklus).
- Status: **Experimentell** (nicht auf einem Produktionsvolume verwenden).

Die vorhandenen Patch- und EFI-Funktionen von GoldenBridge für unterstützte macOS-Versionen sind von der unfertigen Golden-Gate-Arbeit getrennt. Die Hardwareunterstützung hängt vom Mac-Modell ab. Sichern Sie Ihre Daten, bevor Sie System- oder Starteinstellungen ändern.

## GoldenBridge installieren

Verwenden Sie ein Release-Paket nur, wenn es von den Projektverantwortlichen veröffentlicht wurde. Prüfen Sie die Prüfsumme anhand von [CHECKSUMS.md](CHECKSUMS.md). Dieser Quellcode enthält keinen geprüften Golden-Gate-Installer.

## Sprachen

Die App-Oberfläche ist auf Englisch, Französisch, vereinfachtem Chinesisch, Deutsch, Spanisch und Italienisch verfügbar. Wählen Sie **Einstellungen → App → Sprache** und starten Sie GoldenBridge neu. Dieses README ist über die obigen Links in denselben sechs Sprachen verfügbar.

## Aus dem Quellcode erstellen

Siehe [SOURCE.md](SOURCE.md) und [BUILD-FROM-SOURCE-STEP-BY-STEP.md](BUILD-FROM-SOURCE-STEP-BY-STEP.md).

## Lizenz

Siehe [LICENSE.txt](LICENSE.txt) und [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
