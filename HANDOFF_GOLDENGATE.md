# Note de passation technique — GoldenBridge / Golden Gate hybride

Date de la passation : 15 décembre 2026 (heure client, Indian/Reunion)

## 1. Objectif global

Adapter GoldenBridge dans /Users/gabriel/Desktop/GoldenBridge pour expérimenter un installateur macOS 27 Golden Gate multi-Mac Intel, y compris les Mac T1/T2. Le concept demandé combine le système et le userland arm64e Golden Gate, le runtime de traduction hao-runtime, ainsi que les composants Intel x86_64 de Tahoe 25G342 (noyau, extensions et collections noyau). L’EFI doit rester générée dynamiquement par le moteur de modèle de GoldenBridge. Le mode doit rester isolé pour ne pas modifier le démarrage Tahoe par défaut.

Objectif utilisateur final : une entrée d’installation expérimentale dans la GUI, un post-patch qui sélectionne les sources Tahoe selon le matériel et une image réellement démarrable/flashable. Aucune image installable ni prise en charge post-patch Golden Gate n’est actuellement produite.

## 2. Déjà effectué, compilé ou vérifié

### Sources modifiées

- third_party/hao-runtime/src/spawn_pref.c : shim pour les SDK macOS qui ne définissent pas O_CLOFORK, avec la valeur XNU 0x08000000.
- third_party/hao-runtime/src/runtime.c : déclaration de _dyld_get_dlopen_image_header absente des headers de l’ancien SDK.
- bridgepatcher/hybrid_builder/goldengate_extractor.py : orchestrateur expérimental pour monter les DMG Golden Gate en lecture seule, générer le payload hao et extraire les donneurs Tahoe. Dernière modification : ajoute System/Library/Kernels/kernel à la recette donneur, résout boot_layout en chemin absolu et inscrit tahoe_kernel_found dans le rapport. Cette dernière version n’a pas été recompilée/revérifiée après sa modification.
- bridgepatcher/efi_builder/build.py : suppression de l’ancien contrôle qui assimilait l’OS hôte à la cible Golden Gate et ouvrait apple.com. Le log rappelle que self.model sélectionne toujours la configuration matérielle et T1/T2. Cette version avait passé py_compile.
- store/artifacts/bridgepatcher-golden-hybrid-prototype/runtime-payload-2/staging.json : rapport de staging. Il a été mis à jour pour pointer vers les donneurs copiés sous store/artifacts/.../tahoe-donors, et énumère des prérequis encore manquants. Il est maintenant partiellement périmé : une extraction distincte a depuis produit un noyau dans un dossier temporaire, mais elle a été interrompue et ce noyau n’a pas été promu dans le dossier donneur final.

Le dépôt parent n’a pas de métadonnées Git (.git absent dans cette copie). Les modifications précédentes de build.py, hao-runtime et l’extracteur étaient déjà présentes au début de la dernière requête utilisateur.

### Compilation et exécutions déjà réussies

- make -j4 dans third_party/hao-runtime a réussi sur ce Mac Intel/Darwin 25. Les sorties build/libhao.dylib, build/hao, build/hao-stub et build/libhao_swift_compat.dylib sont x86_64. Des avertissements de dépréciation/signedness sont présents, aucune erreur de compilation.
- hao-image-payload a réussi pour Golden Gate 26B131 : 963 programmes intégrés, contrôle d’identité sans différences, correction dyld indiquée comme fixed. Payload : store/artifacts/bridgepatcher-golden-hybrid-prototype/runtime-payload-2, environ 59 MB.
- Première extraction Tahoe 25G342 avec la recette upstream intel-donors.json : signature Apple valide, 62 entrées trouvées, zéro manque requis ou optionnel. Sortie initiale : store/tmp/hybrid-tahoe-donors.
- Cette sortie initiale a été copiée par clone APFS vers store/artifacts/bridgepatcher-golden-hybrid-prototype/tahoe-donors, environ 9,8 GB. Son BootKernelExtensions.kc est un Mach-O x86_64. La recette n’y extrait pas System/Library/Kernels/kernel.
- La GUI a été lancée depuis la source avec ./GoldenBridge-GUI.command. Le journal montre l’initialisation de MainFrame sans traceback. Le processus de vérification a ensuite été arrêté avec Ctrl-C.
- python3 -m py_compile avait réussi pour build.py et l’ancienne version de goldengate_extractor.py; voir la réserve ci-dessus pour la dernière édition.

### Extraction noyau supplémentaire en cours au moment de la coupure

Une recette temporaire a ajouté System/Library/Kernels/kernel à la liste donneuse. Sortie partielle : store/tmp/hybrid-tahoe-donors-kernel5. Avant interruption, le fichier existait et file l’identifiait comme Mach-O executable x86_64 (~18 MB). Le processus complet n’a pas terminé son étape de reconstruction BaseSystem; ne pas considérer cette sortie comme un rapport final validé.

Le fichier de recette temporaire est store/tmp/tahoe-hybrid-requirements.json, avec boot_layout absolu vers third_party/hao-patcher/release/host-tools/tahoe-donors/recipes/intel-boot-layout.tsv. Plusieurs sorties incomplètes d’essais précédents existent aussi : store/tmp/hybrid-tahoe-donors-kernel, ...-kernel2, ...-kernel3, ...-kernel4. Ne pas réutiliser ces chemins si l’outil refuse un dossier de sortie déjà existant.

## 3. État exact à l’interruption

- À la demande explicite d’arrêter, le processus release/unpack/donor-inputs pour hybrid-tahoe-donors-kernel5 a été interrompu par Ctrl-C. La traceback se terminait dans une lecture/copie de payload (shutil.copyfileobj → zipfile → inplace.py). Il n’y a plus de commande active connue.
- Aucun fichier source n’était en train d’être édité lorsque la coupure est arrivée. La dernière édition de code concernait bridgepatcher/hybrid_builder/goldengate_extractor.py (recette kernel et boot_layout absolu).
- Un kmutil create --new sys --arch x86_64 ... --kdk store/tmp/KDK_26.7.3_25G342.kdk a échoué avant de produire une collection : “Missing Developer Kit: As of macOS 13.0, you will need to install a KDK matching your build 25G342 to rebuild kernel collections.” Le chemin KDK extrait localement et un KDKInfo.plist temporaire ne suffisent donc pas à faire reconnaître le KDK par kmutil.
- Le KDK DMG a été monté en lecture seule sur store/tmp/kdk-25G342-mount; vérifier avec hdiutil info puis détacher ce montage au début de la reprise.
- Le KDK pkg a été développé dans store/tmp/kdk-25G342-expanded (~4,7 GB), et cloné sous store/tmp/KDK_26.7.3_25G342.kdk. Ces dossiers sont temporaires; aucun KDK n’a été installé dans /Library/Developer/KDKs.
- L’image Golden Gate n’a pas été construite. La clé USB n’a pas été touchée. staging.json contient "bootable_installer": false.

## 4. Tâches restantes prioritaires

1. Reprendre proprement l’extraction donneur avec kernel : vérifier store/tmp/hybrid-tahoe-donors-kernel5/report.json, son état/étape finale et le rapport de manque; ne copier le noyau dans les donneurs d’artefact qu’après extraction complète et validation du build 25G342.
2. Établir la voie de construction des KernelCollections. kmutil n’a pas accepté le KDK non installé. Déterminer une manière isolée et reproductible de fournir un KDK reconnu, sans modifier l’installation courante inutilement. Construire Boot/SystemKC x86_64 sur une racine de travail jetable avec le kernel et les kexts Tahoe; valider architectures, versions et chemins de sortie. Ne jamais prétendre que le KC a été produit avant cela.
3. Assembler l’OS installable : la simple liste de fichiers dans filesystem.dmg/OS cryptex + runtime + donneurs n’est pas un installateur. Il reste à assembler une structure APFS/System/Data/Preboot/Recovery valide, l’environnement Recovery/Install, le kernel, les KCs et une EFI dynamique. Vérifier l’image hors clé avant d’activer un chemin GUI qui formate un disque.
4. Ajouter Enable Golden Gate Hybrid Mode (hao-runtime) isolé : booléen explicite par cible, désactivé par défaut. Quand et seulement quand il est actif, ajouter les réglages/boot args précis requis par le payload hao; ne pas changer les EFI Tahoe standard. Le builder doit continuer à recevoir le modèle choisi de GoldenBridge et préserver sa matrice T1/T2, GPU, USB, Wi-Fi, audio.
5. Root patches Darwin 26 : étendre le plafond de détection seulement derrière le mode hybride et une disponibilité de donneurs/KDK validée. La branche Darwin26 doit sélectionner les sources x86_64 Tahoe correspondant au matériel. Le root patcher normal actuel fusionne un KDK dans le volume racine et reconstruit les collections; il faut l’isoler pour ne pas modifier dyld_shared_cache, binaires arm64e ou le runtime hao. Le simple changement _max_os = golden_gate est insuffisant et peut rendre un chemin dangereux.
6. GUI installateur : ajouter macOS 27.0 Golden Gate [Experimental Hybrid] uniquement si les artefacts vérifiés indiquent une image complète. Avant toute opération destructive, afficher l’avertissement et la confirmation existants/adaptés. Ne pas flasher le dossier runtime-payload-2 comme s’il était un DMG installable.
7. Valider : python3 -m py_compile sur les modules modifiés, lancer ./GoldenBridge-GUI.command et constater l’initialisation GUI, puis valider le DMG/image sur un support de test non destructif avant d’offrir l’action d’effacement USB.

## Chemins utiles

- Racine : /Users/gabriel/Desktop/GoldenBridge
- Runtime source/build : third_party/hao-runtime et third_party/hao-runtime/build
- Patcher de référence : third_party/hao-patcher
- Golden Gate payload : store/artifacts/golden-gate-userspace-26B131-20261111-233e85a09887/payload
- Tahoe InstallAssistant : store/installers/25G342/InstallAssistant.pkg
- KDK DMG : store/inputs/kdk-25G342/Kernel_Debug_Kit_26.7.3_build_25G342.dmg
- Lancement GUI : cd /Users/gabriel/Desktop/GoldenBridge && ./GoldenBridge-GUI.command

