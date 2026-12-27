---
layout: home

hero:
  name: GoldenBridge
  tagline: Patching macOS on unsupported Intel Macs
  image:
    src: /homepage.png
    alt: GoldenBridge
  actions:
    - theme: brand
      text: Project status →
      link: /START
    - theme: alt
      text: Source and build notes
      link: https://github.com/organisation-arcadia/GoldenBridge

features:
  - title: Golden Gate 27 is experimental
    details: "Hybrid support is incomplete. GoldenBridge does not currently produce a bootable or flashable Golden Gate installer, and post-install patching is not ready. Do not erase a disk for this mode."
    link: https://github.com/organisation-arcadia/GoldenBridge/blob/main/HANDOFF_GOLDENGATE.md
    linkText: Read current engineering status
  - title: Existing macOS patching
    details: "GoldenBridge also contains established EFI and system patching workflows for supported releases. Hardware compatibility depends on the Mac model and OS version."
    link: /MODELS
  - title: Six interface languages
    details: "The app includes English, French, Simplified Chinese, German, Spanish and Italian. Change the language in Settings → App → Language, then restart the app."
  - title: Back up before system changes
    details: "Boot and system patching can affect startup and system security. Keep a current backup and review the model-specific documentation before proceeding."

footer: "Developed and maintained by Gabriel VIENNE and Arcadia Contributors. This product includes software developed by Dortania and OpenCore Legacy Patcher contributors."
---

<HomeAnnouncements />
