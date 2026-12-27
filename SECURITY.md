# Politique de sécurité

## Versions prises en charge

Les correctifs de sécurité sont appliqués exclusivement à la dernière version officielle. Pour garder votre système sécurisé, utilisez toujours l’étiquette de version la plus récente.

| Version / Branche | Prise en charge |
| :--- | :--- |
| Dernière version étiquetée | :white_check_mark: |
| Pré-versions / Étiquettes brouillons | Au cas par cas |
| Versions antérieures / Obsolètes | :x: |

Veuillez consulter la [page officielle des versions](../../releases) du projet pour confirmer que vous utilisez la version la plus récente.

---

## Certificats SHA256

Les forks doivent également inclure dans leurs étiquettes de version les certificats SHA256 de leur projet, afin que les utilisateurs puissent facilement les vérifier. Les forks ne doivent pas simplement copier-coller le fichier SHA256 du projet principal et le téléverser dans les versions.

## Divulgation des vulnérabilités dans les forks

Pour garantir une **divulgation responsable des vulnérabilités** dans les forks, ceux-ci doivent activer les rapports privés de vulnérabilité via la section Security and quality (Sécurité et qualité) puis activer Private Vulnerability Report.

## Signaler une vulnérabilité

Nous préconisons fortement la **divulgation responsable des vulnérabilités**. Si vous découvrez une faille de sécurité dans ce projet, **n’ouvrez pas** de ticket public, de demande de fusion ni de discussion publique, sauf si vous signalez dans un fork ayant désactivé les rapports privés de vulnérabilité pour une raison quelconque.

### Méthode de signalement privilégiée
1. Accédez à l’onglet **Security** (Sécurité) de ce dépôt.
2. Cliquez sur **Report a vulnerability** pour ouvrir un rapport privé de vulnérabilité.
3. Fournissez les étapes complètes de reproduction ainsi qu’une **preuve de concept sûre (PoC)**.
   * *Une preuve de concept sûre doit déclencher un comportement inoffensif et vérifiable (comme l’écriture d’un journal texte bénin ou la création d’un fichier temporaire sur le Bureau), sans déployer ni exécuter de charge utile malveillante.*

### Méthode de signalement de secours
Si vous souhaitez signaler une vulnérabilité dans un fork qui a désactivé les rapports privés de vulnérabilité, ouvrez plutôt un rapport de bogue, en sélectionnant « Not applicable » pour le modèle de Mac, en indiquant un tiret (-) pour la version de macOS et en choisissant « Security vulnerability » pour le type de problème — dans le fork lui-même, et non dans le projet principal.

---

## Signalements hors périmètre

Ce projet assouplit volontairement certains contrôles de sécurité du système afin de permettre une compatibilité matérielle étendue. Les éléments suivants sont fondamentaux pour la conception du projet et sont strictement **hors périmètre** :

* **Modifications de System Integrity Protection (SIP) :** la désactivation ou l’assouplissement de la configuration SIP nécessaire pour injecter des extensions noyau personnalisées.
* **Assouplissements d’Apple Mobile File Integrity (AMFI) :** la désactivation des vérifications AMFI requise pour exécuter des pilotes de runtime patchés.
* **Contournements de la sécurité de démarrage et de la validation des bibliothèques :** les ajustements de politique système nécessaires pour contourner les restrictions matérielles natives de la plateforme.
* **Exception : si un attaquant pouvait amener le programme à injecter des politiques pour Macs T2 sur des systèmes non-T2 afin de réduire volontairement la sécurité, ou l’inverse, alors ce cas n’est pas hors périmètre et doit être signalé immédiatement.**

Les signalements concernant ces contournements volontaires seront clos comme **By Design** (par conception).

---

## Avis d’authenticité et de vérification

Les forks ne doivent pas imiter le nom du projet (typosquatting), par exemple en utilisant un `е` cyrillique dans `GoldеnBridge`. Les anciens noms du projet et leurs variantes sont également considérés comme des noms trompeurs : ils imitent GoldenBridge. Si des utilisateurs détectent de tels forks, ils doivent le signaler immédiatement au mainteneur via les Issues. Voici un exemple d’imitation de nom :
<img width="1712" height="910" alt="image" src="https://github.com/user-attachments/assets/cce043f6-90bd-478a-a4dd-edab048cb79e" />

De plus, les forks ne doivent pas falsifier leur numéro de version pour laisser croire qu’il est plus récent qu’il ne l’est sans indiquer que leur projet n’est pas affilié à Gabriel VIENNE et Arcadia Contributors. Voici un exemple de falsification de version :
<img width="1712" height="910" alt="image" src="https://github.com/user-attachments/assets/f114a2e9-a41a-40b6-a8dc-aad2a20bb1d4" />

### Téléchargeurs tiers et instructions de « correction »
GoldenBridge est distribué uniquement sous la forme de `GoldenBridge.pkg` (et de son désinstallateur et de `AutoPkg-Assets.pkg`) sur la [page officielle des versions](../../releases) de ce dépôt. Les téléchargeurs, enveloppeurs et applications d’installation tiers qui récupèrent GoldenBridge à votre place ne sont pas affiliés à ce projet, même s’ils téléchargent le paquet authentique : ils peuvent le modifier, le renommer ou le reconditionner, et nous ne pouvons pas garantir ce qu’ils exécutent sur votre Mac.

L’installation ou la réparation de GoldenBridge ne nécessite jamais de commande Terminal, de script de « correction » ni d’utilitaire provenant d’ailleurs : vous téléchargez le `.pkg` et vous l’ouvrez. GoldenBridge ne demande votre mot de passe d’administrateur que via l’invite d’autorisation propre à macOS. Si une application, un site web, un commentaire de ticket, un message de forum ou une discussion vous demande de coller une commande dans le Terminal, d’exécuter un script ou de saisir votre mot de passe ailleurs pour « corriger » GoldenBridge, ne le faites pas. Signalez-le au mainteneur via les Issues.

### Vérification des versions officielles
Pour vous protéger contre les attaques par homoglyphes (par exemple des noms de dépôts imitateurs utilisant des caractères cyrilliques/Unicode) et les étiquettes de version falsifiées, vérifiez toujours l’intégrité des binaires :

1. Obtenez les versions **uniquement** depuis les étiquettes officielles du dépôt.
2. Vérifiez les archives de version téléchargées à l’aide des **sommes de contrôle SHA-256** publiées :
   shasum -a 256 <Downloaded-File>.zip

   Les sommes de contrôle figurent dans les notes de version (sous « Asset Information ») et dans [CHECKSUMS.md](CHECKSUMS.md). Elles sont enregistrées automatiquement lors du téléversement des fichiers. CHECKSUMS.md ne reçoit jamais que des ajouts de sommes de contrôle, jamais de modifications : si un fichier d’une version venait à être remplacé, sa somme d’origine resterait présente et la nouvelle serait signalée comme modifiée.

Voici un exemple d’imitation de nom :
<img width="1712" height="910" alt="image" src="https://github.com/user-attachments/assets/cce043f6-90bd-478a-a4dd-edab048cb79e" />
