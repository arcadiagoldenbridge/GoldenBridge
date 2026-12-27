<div align="center">

[🇬🇧 English](README.en.md) · [🇫🇷 Français](README.fr.md) · [🇨🇳 简体中文](README.zh.md) · [🇩🇪 Deutsch](README.de.md) · [🇪🇸 Español](README.es.md) · [🇮🇹 Italiano](README.it.md)

# GoldenBridge

**Développé et maintenu par Gabriel VIENNE et Arcadia Contributors**

Projet expérimental de correctifs macOS pour les Mac Intel non pris en charge, y compris les modèles T1 et T2.

</div>

## État de Golden Gate

La prise en charge hybride de Golden Gate 27 est expérimentale et incomplète. Le projet ne produit actuellement aucun programme d’installation Golden Gate démarrable ou prêt à flasher, et les correctifs post-installation ne sont pas prêts. N’utilisez pas la charge utile expérimentale comme programme d’installation et n’effacez aucun disque pour ce mode. Consultez [HANDOFF_GOLDENGATE.md](HANDOFF_GOLDENGATE.md) pour l’état technique et les travaux restants.

État actuel de macOS 27 Golden Gate :
- Noyau hybride Darwin 27.2.0 + T2 (`j214kap`) + APFS (`is_arv_enabled=0`) + caches dyld (`x86_64h`/`arm64e`) : fonctionnels au boot.
- Émulation user-space `hao-runtime` (`arm64e` -> `x86_64`) : **3/9 démons critiques validés jusqu’à `main()`** (`launchd`, `xpcproxy`, `syslogd`), 6 démons en cours de résolution (`opendirectoryd`, `securityd`, `cfprefsd`, `distnoted`, `WindowServer`, `loginwindow` — cycle de parcours des classes `libobjc`).
- Statut : **Expérimental** (ne pas utiliser sur un volume de production).

Les fonctions existantes de correctifs et de génération EFI de GoldenBridge pour les versions de macOS prises en charge sont distinctes de ce travail Golden Gate inachevé. La compatibilité dépend du modèle de Mac. Sauvegardez vos données avant toute modification du système ou du démarrage.

## Installer GoldenBridge

Utilisez un paquet de version uniquement lorsqu’il est publié par les responsables du projet. Vérifiez son empreinte dans [CHECKSUMS.md](CHECKSUMS.md). Cette copie des sources ne fournit pas d’installateur Golden Gate validé.

## Langues

L’application propose une interface en anglais, français, chinois simplifié, allemand, espagnol et italien. Choisissez **Réglages → App → Langue**, puis redémarrez GoldenBridge pour appliquer le choix. Ce README existe dans les six langues via les liens ci-dessus.

## Compiler depuis les sources

Consultez [SOURCE.md](SOURCE.md) et [BUILD-FROM-SOURCE-STEP-BY-STEP.md](BUILD-FROM-SOURCE-STEP-BY-STEP.md).

## Licence

Consultez [LICENSE.txt](LICENSE.txt) et [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
