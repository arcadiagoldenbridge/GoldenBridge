# Outil auxiliaire privilégié de GoldenBridge

`com.goldenbridge.privileged-helper` est l’outil auxiliaire privilégié (Privileged Helper Tool) de GoldenBridge.

L’architecture est la suivante :
1. L’application principale (`GoldenBridge.app`) envoie des arguments à l’outil auxiliaire privilégié pour qu’il les exécute.
2. L’outil auxiliaire privilégié vérifie la signature de code du processus appelant : il doit s’agir de l’application (identifiant `com.goldenbridge.goldenbridge`), signée exactement avec le même certificat que l’outil lui-même, avec une signature valide et le runtime durci (hardened runtime) (voir « Ce que l’outil vérifie » ci-dessous).
3. L’outil auxiliaire privilégié exécute alors la commande et renvoie la sortie à l’application principale.

L’outil auxiliaire peut exécuter du code en tant que root grâce au bit « Set UID » présent sur le fichier.


## Exécution depuis les sources

Lorsque GoldenBridge est lancé depuis les sources, il lui manque une signature de code acceptée par l’outil auxiliaire : les commandes root passant par celui-ci échouent. L’application se rabat alors sur la demande de votre mot de passe d’administrateur.

Autre solution : compilez l’outil auxiliaire privilégié en mode debug :
```
make debug
```

Ensuite, lorsque vous compilez `GoldenBridge.pkg`, la version debug de l’outil auxiliaire sera utilisée.


### Considérations de sécurité

Un outil auxiliaire DEBUG ignore entièrement la vérification de l’appelant : tout processus exécuté sous votre compte utilisateur peut s’en servir pour lancer les commandes de sa liste d’autorisation en tant que root. Ne l’utilisez que sur une machine de test.

Préférez plutôt une version publiée signée : soit avec votre propre certificat Apple [« Developer ID Application »](https://developer.apple.com/help/account/create-certificates/create-developer-id-certificates/), soit avec un certificat auto-signé gratuit (section suivante). Dans les deux cas, rien n’est à modifier dans `main.m` : l’outil épingle le certificat avec lequel il est lui-même signé.

Si cela n’est pas possible, nous recommandons d’utiliser [les binaires précompilés de GoldenBridge](../../SOURCE.md).


## Auto-signature de l’outil auxiliaire privilégié — à préférer à make debug

Une version publiée auto-signée conserve la vérification de l’appelant sans avoir à acheter un Apple Developer ID.

### Ce que l’outil vérifie (versions publiées)

1. Sa propre signature doit être valide. Son **certificat feuille** devient l’empreinte épinglée. S’il a été compilé avec `make CERT_SHA256=...`, ce certificat doit également avoir exactement ce SHA-256, sinon l’outil refuse de s’exécuter.
2. Le **processus parent en cours d’exécution** doit satisfaire

   ```
   identifier "com.goldenbridge.goldenbridge"
   ```

   vérifié avec `SecCodeCheckValidity` (processus en cours) et `SecStaticCodeCheckValidity` (strict, sur disque) - une application modifiée ou un bloc de signature greffé sur un autre binaire échoue.
3. Le SHA-256 du certificat feuille de cette signature validée doit être égal au SHA-256 du certificat de l’outil lui-même. L’exigence ne contient volontairement aucune clause `certificate leaf = H"..."`: ce hachage est toujours en SHA-1, et la vérification du certificat ne repose pas du tout sur SHA-1.
4. L’appelant doit utiliser le runtime durci (hardened runtime) (sinon erreur 172), afin que l’injection DYLD ou un débogueur ne puisse pas transformer la véritable application en client.

Ainsi, **l’application et l’outil auxiliaire doivent être signés avec le même certificat**, et l’application avec le runtime durci.

### 0. Prérequis (une seule fois)

```
xcode-select --install          # clang, codesign, make - à ignorer si Xcode est installé
```

`openssl` (LibreSSL, fourni avec macOS) suffit pour le script de certificat.

### 1. Créer le certificat (une seule fois)

```
cd ci_tooling/privileged_helper_tool
./create-signing-certificate.sh
```

Le script demande trois choses : un **nouveau mot de passe** pour le trousseau de signature (choisissez-en un qui n’est *pas* votre mot de passe de connexion), le même mot de passe pour le déverrouiller, puis une troisième fois pour que `codesign` puisse utiliser la clé.

L’identité est placée dans son propre trousseau, `~/Library/Keychains/goldenbridge-signing.keychain-db` - **et non** dans le trousseau de connexion. Un trousseau créé avant le renommage en GoldenBridge (`oclp-signing.keychain-db`, certificat « OCLP Self Signed », identifiant legacy) continue d’être utilisé par les scripts et `Build-Project.command` tant qu’aucun `goldenbridge-signing.keychain-db` n’existe. Seul `codesign` peut utiliser la clé, le trousseau se verrouille après 5 minutes d’inactivité et lors de la mise en veille, et `Build-Project.command` le reverrouille après chaque compilation.

À la fin, le script affiche le **SHA-256** du certificat. Notez-le : `verify-signature.sh` le compare à ce dernier, et vous pouvez le coder en dur dans l’outil auxiliaire (étape 2). Relancer le script avec le certificat déjà en place réaffiche ce SHA-256.

Pourquoi un trousseau séparé : avec un certificat auto-signé, la clé privée *est* la racine de confiance. Si elle était déverrouillée dans le trousseau de connexion, tout processus exécuté sous votre compte utilisateur pourrait signer un client accepté par l’outil. Si le script trouve le certificat dans le trousseau de connexion (ou Système), il s’arrête ; `./create-signing-certificate.sh --force` le supprime de là et en crée un nouveau.

Vérifiez qu’une seule identité est trouvée :

```
security find-identity -v -p codesigning | grep "GoldenBridge Self Signed"
```

Si elle apparaît deux fois, `codesign` signale « ambiguous » : lancez `./create-signing-certificate.sh --force`, ou signez avec le SHA-1 plutôt qu’avec le nom (`codesign -s <SHA-1> ...`).

### 2. Compiler l’outil auxiliaire

```
make                                   # version publiée - conserve la vérification de l’appelant
```

Facultatif :

```
make CERT_SHA256=<SHA-256 de l’étape 1> # code aussi votre certificat en dur dans le binaire
make ARCHS="-arch x86_64 -arch arm64"  # force Universal (par défaut Intel seul avant macOS 11 Big Sur)
make CLIENT_ID=<identifiant de bundle>  # uniquement si vous avez modifié l’identifiant de bundle de l’application
```

`make debug` n’est **pas** ce qu’il vous faut ici : il désactive la vérification.

### 3a. Tout signer avec Build-Project.command (recommandé)

Depuis la racine du dépôt :

```
python3 Build-Project.command
```

Le script signe l’outil auxiliaire que vous venez de compiler **et** l’application avec la même identité et le runtime durci, puis construit les paquets. macOS demande le mot de passe du trousseau de signature à la première utilisation de la clé par `codesign` (le trousseau est ensuite de nouveau verrouillé). Si vous avez plusieurs identités de signature de code, choisissez-la explicitement :

```
python3 Build-Project.command --application-signing-identity "GoldenBridge Self Signed"
```

Un certificat auto-signé de *signature de code* ne peut pas signer de paquets d’installation (cela exige un certificat « Developer ID Installer ») : les fichiers `.pkg` restent donc non signés ; laissez `--installer-signing-identity` vide.

Installez `dist/GoldenBridge.pkg`. L’application est placée dans `/Library/Application Support/gabriel-vienne/GoldenBridge` et l’outil auxiliaire dans `/Library/PrivilegedHelperTools/` avec le bit setuid.

### 3b. Signer et installer l’outil auxiliaire à la main (outil auxiliaire uniquement)

Uniquement nécessaire si vous recompilez l’outil auxiliaire sans recompiler l’application. L’application doit déjà être signée avec le même certificat, sinon l’outil la refusera (erreur 167).

```
security unlock-keychain ~/Library/Keychains/goldenbridge-signing.keychain-db
codesign -f -s "GoldenBridge Self Signed" --options runtime com.goldenbridge.privileged-helper
security lock-keychain ~/Library/Keychains/goldenbridge-signing.keychain-db
codesign --verify --strict -vv com.goldenbridge.privileged-helper
sudo ./install.sh                      # refuse les binaires non signés/ad-hoc, définit root:wheel 4755
```

macOS 10.15 et antérieurs : ajoutez `--timestamp=none` à `codesign`.

La signature manuelle de l’application fonctionne de la même manière, mais nécessite `--deep`, le runtime durci et les entitlements :

```
codesign -f --deep -s "GoldenBridge Self Signed" --options runtime \
  --entitlements ../entitlements/entitlements.plist ../../dist/GoldenBridge.app
```

### 4. Vérifier ce que vous exécutez

Une version auto-signée n’est pas notariée : Gatekeeper affiche donc toujours un avertissement au premier lancement. Avant d’accepter cet avertissement, vérifiez qu’il s’agit bien de votre version :

```
./verify-signature.sh                                  # application installée + outil auxiliaire, SHA-256 depuis le trousseau de signature
./verify-signature.sh <app> <helper> <SHA-256>         # chemins / SHA-256 explicites (par exemple après --export)
```

Le script compare le SHA-256 du certificat feuille de l’application et de l’outil auxiliaire avec le vôtre, exécute exactement l’exigence appliquée par l’outil et vérifie le runtime durci ainsi que les permissions de l’outil. N’ouvrez l’application que si le script se termine par « All checks passed » : clic droit > Ouvrir, ou sur macOS 15 et plus récent Réglages Système > Confidentialité et sécurité > « Ouvrir quand même ».

### 5. Ensuite

Conservez la clé hors de la machine entre les compilations (facultatif, recommandé) :

```
./create-signing-certificate.sh --export /Volumes/USB/goldenbridge-signing.p12   # propose de supprimer le trousseau
./create-signing-certificate.sh --import /Volumes/USB/goldenbridge-signing.p12   # avant la compilation suivante
```

Le SHA-256 reste identique après export/import : l’application et l’outil auxiliaire continuent de fonctionner ensemble.

Si vous **remplacez** le certificat (`--force`), le SHA-256 change : recompilez et resignez **l’outil auxiliaire et l’application**, puis réinstallez-les. Un ancien outil refusera une application nouvellement signée, et inversement.

Mainteneurs : commitez le binaire recompilé de l’outil auxiliaire dans le dépôt, sinon les paquets continueront d’utiliser l’ancien.

### Dépannage

| Code de sortie de l’outil | Signification | Solution |
|---|---|---|
| 161 / 162 | bit setuid absent ou non effectif | `sudo ./install.sh`, ou réinstaller le paquet |
| 165 | l’outil lui-même est non signé, signé ad-hoc ou sa signature est corrompue | le signer (3a/3b) et réinstaller |
| 167 | l’application n’est pas signée avec le certificat de l’outil, a un autre identifiant ou a été modifiée | resigner l’application et l’outil avec la même identité ; `./verify-signature.sh` indique quel côté diffère |
| 172 | l’application a été signée sans le runtime durci | resigner l’application avec `--options runtime` (Build-Project.command le fait automatiquement) |

Pour les codes 165, 167 et 172, l’application cesse d’utiliser l’outil auxiliaire pour le reste de la session et demande à la place le mot de passe d’administrateur.
