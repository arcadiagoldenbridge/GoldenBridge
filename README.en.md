<div align="center">

[🇬🇧 English](README.en.md) · [🇫🇷 Français](README.fr.md) · [🇨🇳 简体中文](README.zh.md) · [🇩🇪 Deutsch](README.de.md) · [🇪🇸 Español](README.es.md) · [🇮🇹 Italiano](README.it.md)

# GoldenBridge

**Developed and maintained by Gabriel VIENNE and Arcadia Contributors**

An experimental macOS patching project for unsupported Intel Macs, including T1 and T2 models.

</div>

## Golden Gate status

Golden Gate 27 hybrid support is experimental and incomplete. The project does not currently produce a bootable or flashable Golden Gate installer, and post-install patching is not ready. Do not use the experimental payload as an installer or erase a disk for this mode. See [HANDOFF_GOLDENGATE.md](HANDOFF_GOLDENGATE.md) for the engineering status and remaining work.

Current state of macOS 27 Golden Gate:
- Hybrid kernel Darwin 27.2.0 + T2 (`j214kap`) + APFS (`is_arv_enabled=0`) + dyld caches (`x86_64h`/`arm64e`): functional at boot.
- User-space emulation `hao-runtime` (`arm64e` -> `x86_64`): **3/9 critical daemons validated up to `main()`** (`launchd`, `xpcproxy`, `syslogd`), 6 daemons being resolved (`opendirectoryd`, `securityd`, `cfprefsd`, `distnoted`, `WindowServer`, `loginwindow` — `libobjc` class-list traversal cycle).
- Status: **Experimental** (do not use on a production volume).

GoldenBridge's existing patching and EFI features for supported macOS versions are separate from this unfinished Golden Gate work. Hardware support varies by Mac model. Back up your data before changing system or boot configuration.

## Install GoldenBridge

Use a release package only when it is published by the project maintainers. Verify its checksum against [CHECKSUMS.md](CHECKSUMS.md). This source checkout does not provide a validated Golden Gate installer.

## Languages

The app includes English, French, Simplified Chinese, German, Spanish and Italian interface translations. Choose **Settings → App → Language** and restart GoldenBridge to apply the selection. This README is available in the same six languages using the links above.

## Build from source

See [SOURCE.md](SOURCE.md) and [BUILD-FROM-SOURCE-STEP-BY-STEP.md](BUILD-FROM-SOURCE-STEP-BY-STEP.md).

## License

See [LICENSE.txt](LICENSE.txt) and [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
