# GoldenBridge

**Version: 0.6.0-exp**

[![Status](https://img.shields.io/badge/status-experimental-red)](#status)
[![Platform](https://img.shields.io/badge/platform-macOS%2027%20Golden%20Gate-blue)](#architecture)
[![License](https://img.shields.io/badge/license-see%20LICENSE-lightgrey)](LICENSE.txt)

GoldenBridge is an experimental macOS patching project for unsupported Intel Macs,
including T1 and T2 models. It provides a hybrid macOS 27 "Golden Gate" boot
chain (kernel, kexts, dyld caches) and a user-space simulator for the boot chain.

**Status: experimental.** Golden Gate 27 hybrid support is incomplete. This project
does not currently produce a bootable or flashable Golden Gate installer, and
post-install patching is not ready. Do not treat the experimental payload as an
installer or erase a disk for this mode. See [HANDOFF_GOLDENGATE.md](HANDOFF_GOLDENGATE.md).

## Architecture

- Hybrid boot chain: macOS 27 Golden Gate on Intel / T2 Macs.
- Kernel extensions: `HaoExec.kext`, `IntelCommpage.kext`, `BootKernelExtensions.kc`
  (203 kexts, Tahoe).
- User-space simulator: `tests/host/boot-chain-sim.sh` (9 system daemons).
- Runtime: `third_party/hao-runtime` (guest arm64e emulation on host x86_64).

## Components

| Component | Status |
|---|---|
| Kernel (BootKernelExtensions.kc) | experimental |
| HaoExec.kext | experimental |
| IntelCommpage.kext | experimental |
| dyld patching (x86_64h/arm64e) | in progress |
| boot-chain-sim.sh (9 daemons) | 0/9 PASS (cfprefsd SIGABRT) |
| payload_hybrid / manifest | pending 9/9 PASS |

## Usage

Build instructions: [SOURCE.md](SOURCE.md) ·
[BUILD-FROM-SOURCE-STEP-BY-STEP.md](BUILD-FROM-SOURCE-STEP-BY-STEP.md).

Language-specific overviews: [English](README.en.md) · [Français](README.fr.md) ·
[中文](README.zh.md) · [Deutsch](README.de.md) · [Español](README.es.md) ·
[Italiano](README.it.md).

## Repository

- GitHub: https://github.com/Organisation-Arcadia/GoldenBridge
- Pages: https://goldenbridge.github.io

## Crédits & Licence

- **GoldenBridge** — `Organisation-Arcadia`.
- **OpenCore Legacy Patcher** — Dortania. Copyright (c) 2020-2025 Dhinak G,
  Mykola Grymalyuk, and individual contributors. Licence BSD.
- **BridgePatcher** — Albert Müller and BridgePatcher contributors.

GoldenBridge is distributed under the terms of the original BSD licence;
the copyrights above are preserved as required.
