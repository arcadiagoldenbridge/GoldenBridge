# Compiler depuis les sources

GoldenBridge est, à la base, une application Python dotée d’une interface graphique et d’une interface en ligne de commande. Pour lancer le projet depuis les sources, il suffit donc d’invoquer le fichier `GoldenBridge-GUI.command` via Python.

Pour les développeurs souhaitant valider les modifications de la branche principale, vous pouvez utiliser ce lien : [GUI (application graphique)](https://github.com/organisation-arcadia/GoldenBridge/releases)

* **Avertissement** : les versions sans étiquette (untagged) compilées à partir du dernier commit sont des versions de GoldenBridge en cours de développement. Ces versions n’ont pas été testées, ne sont pas garanties fonctionnelles et ne sont pas garanties sûres. Elles peuvent contenir des bogues qui restent à tester. N’utilisez pas de versions sans étiquette sans une bonne raison, et ne les utilisez pas sur votre machine principale. En outre, ces binaires ne doivent pas être utilisés sans avoir d’abord consulté le [CHANGELOG](./CHANGELOG.md).

  **Ne partagez _aucun_ lien vers ces binaires** sur les forums ; veuillez ne lier que vers **ce document uniquement**.
  * De plus, ne répartagez pas ces binaires et ne téléchargez pas de binaires depuis d’autres sites. Utiliser des binaires provenant de sources non fiables constitue un risque de sécurité, car ils peuvent contenir des logiciels malveillants ou des vulnérabilités exploitables corrigées depuis longtemps.
* Les utilisateurs qui lancent de nouvelles versions du projet sans comprendre ce qui a changé et les conséquences de l’installation d’un logiciel en cours de développement risquent davantage de rendre leur installation inutilisable, car ils ne lisent pas les avertissements figurant dans le CHANGELOG. Nous souhaitons réduire ce type de situation au maximum.

## Prise en main

Pour commencer, vérifiez que vous remplissez les conditions minimales :

## Configuration minimale pour compiler le patcher
- Un Mac Intel 64 bits ou un Mac Apple Silicon
- macOS 10.13.6 High Sierra ou plus récent ; pour assurer la compatibilité avec des versions antérieures à Sonoma, vous devez utiliser un hôte ou une machine virtuelle exécutant cette version plus ancienne
- Python 3.13 (seule la version 3.13 a été testée et est recommandée ; le guide explique comment installer Python)
- MacPorts installé (le guide explique comment l’installer)
- OpenSSL installé depuis MacPorts (si vous utilisez celui de Homebrew, il risque de ne pas fonctionner du tout) (sera installé automatiquement pendant la compilation du patcher si ce n’est pas déjà fait)
- Un certificat auto-signé ou un certificat Apple Developer est préférable pour respecter les meilleures pratiques de sécurité
- Les dépendances suivantes installées : requests, pyobjc, wxpython (antérieur à 4.2.5), pyinstaller, packaging, py_sip_xnu, py-applescript, markdown2, macos-pkg-builder, mac-signing-buddy, rich ainsi que toute autre dépendance éventuellement ajoutée dans requirements.txt (le guide explique comment les installer)

## 1. Installer et configurer Python 3.13
1. Rendez-vous sur https://www.python.org/downloads/
2. À côté de Python 3.13, cliquez sur Download
<img width="3104" height="1812" alt="image" src="https://github.com/user-attachments/assets/1840e9fd-306f-41c7-9eaf-a5d5ab732365" />
3. Cliquez sur Download macOS installer
<img width="3104" height="1812" alt="image" src="https://github.com/user-attachments/assets/65955dc2-11bd-4123-abc8-54f73d7a4b40" />
4. Ouvrez le programme d’installation
5. Cliquez sur Continuer / Fortfahren
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/40b3ef6b-0d37-4ee2-ac17-a4589e92f08d" />
6. Cliquez sur Continuer / Fortfahren
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/6ebfef5e-527c-4fa4-98a3-4f61c09bca03" />
7. Cliquez sur Fortfahren / Continuer
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/e04f012a-9064-459c-9006-1d15051057af" />
8. Acceptez la licence en cliquant sur Accepter / Akzeptieren
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/00fa4bb5-b098-4c4a-9d6b-4c100a5f6d67" />
9. Cliquez sur Installer / Installieren
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/58250b14-0046-407b-85f7-439e78b9a19f" />
10. Pendant l’installation, ce dossier s’ouvrira : ne le fermez pas, nous en aurons besoin plus tard.
<img width="2064" height="1096" alt="image" src="https://github.com/user-attachments/assets/298fce88-fe68-45b1-aa32-1dc7d2311787" />
11. Une fois l’installation terminée, cliquez sur Fermer / Schließen
<img width="1578" height="1120" alt="image" src="https://github.com/user-attachments/assets/b3e95e04-1701-44ed-a131-1b65dfbd5fc8" />
12. Retournez dans le dossier qui s’est ouvert automatiquement
13. Double-cliquez sur Install Certificates.command pour installer les certificats
<img width="2064" height="1096" alt="image" src="https://github.com/user-attachments/assets/70a463e9-43a4-4318-afd9-b547c250c928" />



## 2. Installer MacPorts
1. Rendez-vous sur https://guide.macports.org/
2. Sous macOS Package Installer, sélectionnez la version de macOS que vous utilisez actuellement
<img width="3104" height="1812" alt="image" src="https://github.com/user-attachments/assets/b7460abb-d9b0-48d6-8cbc-2d2bf01005de" />
3. Ouvrez le programme d’installation
4. Cliquez sur Continuer / Fortfahren
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/27d9c7db-a86e-4540-9ac9-a3215a0169ca" />
5. Cliquez sur Continuer / Fortfahren
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/fc797e09-b9e0-4f50-b3b1-e4fd47acac09" />
6. Cliquez sur Continuer / Fortfahren
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/8f8f4ac0-c34a-4902-8e47-853ebe6fca07" />
7. Acceptez le contrat de licence en cliquant sur Akzeptieren / Accepter
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/3b923d51-8fd5-4388-9483-aa2a8acc5477" />
8. Cliquez sur Installieren / Installer
<img width="1464" height="1120" alt="image" src="https://github.com/user-attachments/assets/1666d69c-d31e-437b-bade-6b9bb8bef2a0" />
9. Une fois terminé, cliquez sur Fermer / Schließen
<img width="1578" height="1120" alt="image" src="https://github.com/user-attachments/assets/a83dd6ac-2807-4d8b-b735-7f7cccfad45e" />

## 3. Cloner le dépôt GoldenBridge sur votre ordinateur
1. Ouvrez le Terminal et saisissez la commande suivante : git clone https://github.com/organisation-arcadia/GoldenBridge

## 4. Installer toutes les dépendances nécessaires
Toutes les dépendances requises, à l’exception d’OpenSSL, seront installées de cette manière. OpenSSL sera installé pendant le processus de compilation.
1. Saisissez dans le Terminal la commande suivante : cd /Users/[yourusername]/GoldenBridge, en remplaçant [yourusername] par le nom de votre dossier utilisateur
2. Saisissez ensuite dans le Terminal la commande suivante : pip3 install -r requirements.txt

## 5. Créer un certificat auto-signé si vous n’utilisez pas de certificat Apple Developer (recommandé), sauf si vous compilez une version Debug
1. Saisissez la commande suivante et appuyez sur Entrée : /Users/[yourusername]/GoldenBridge/ci_tooling/privileged_helper_tool/create-signing-certificate.sh, en remplaçant [yourusername] par le nom de votre dossier utilisateur
2. Suivez les instructions à l’écran

## 6. Compiler le patcher
La compilation nécessite une connexion Internet et un compte GitHub : elle refuse de démarrer tant que GitHub n’accepte pas votre connexion à ce moment-là (les comptes suspendus et les jetons expirés sont refusés). Elle utilise la variable d’environnement GITHUB_TOKEN ou GH_TOKEN, ou la connexion du CLI GitHub (`gh auth login`). Si aucune de ces méthodes ne fonctionne, elle demande si vous souhaitez vous connecter à GitHub ou abandonner la compilation. La connexion ouvre GitHub dans votre navigateur : avec le CLI GitHub installé, via sa connexion navigateur ; sinon sur la page de création de jeton (https://github.com/settings/personal-access-tokens/new), qui ne demande aucune autorisation et dont vous collez le résultat dans le Terminal. Le jeton collé n’est pas enregistré.

Après la connexion, la compilation vérifie votre compte par rapport au suivi des noms trompeurs (typosquatting) : si vous possédez un répertoire figurant dans la liste de surveillance des imitations ou des usurpations comme imitateur ou usurpation de GoldenBridge, la compilation s’arrête. Renommez ce dépôt et modifiez sa description afin qu’il ne se présente plus comme GoldenBridge (ou supprimez-le), puis relancez la compilation une fois que la prochaine exécution de la surveillance, qui a lieu une fois par jour, l’a marqué comme renommé ou traité. Si vous pensez qu’il s’agit d’une erreur, répondez sur le ticket de suivi.

1. Saisissez la commande suivante dans le Terminal : cd. Un simple `cd` suffit pour quitter le répertoire de l’outil auxiliaire privilégié (Privileged Helper Tool)
2. Saisissez la commande suivante : python3 /Users/[yourusername]/GoldenBridge/Build-Project.command , en remplaçant [yourusername] par le nom de votre dossier utilisateur
3. Si nécessaire, transmettez les arguments suivants :
--ignore-release s’il existe déjà une version dans le dépôt principal correspondant à la version de votre fork que vous souhaitez publier, afin d’ignorer les vérifications
4. Appuyez sur Entrée
5. Suivez les instructions à l’écran

## Versions Universal2 (Intel + Apple Silicon)
Par défaut, le patcher est compilé en application Intel. Pour compiler une seule application fonctionnant nativement sur les Mac Intel et Apple Silicon :
1. Utilisez Python 3.13 de python.org (son programme d’installation est universal2)
2. Installez les dépendances avec `python3 -m ci_tooling.build_modules.universal2 --requirements requirements.txt` au lieu de `pip3 install -r requirements.txt`. pip n’installe que la version Apple Silicon (ou uniquement la version Intel) de paquets tels que wxPython ; cette commande les remplace par des versions universal2
3. Compilez avec `python3 Build-Project.command --target-arch universal2`. Ajoutez `--use-python-openssl` pour utiliser l’OpenSSL fourni avec Python de python.org plutôt que celui de MacPorts

## Versions publiées sur GitHub Actions
La publication d’une version exécute `.github/workflows/build-release.yml` : elle compile l’application universal2 avec Python 3.13 sur un runner macOS GitHub et joint GoldenBridge.pkg, GoldenBridge-Uninstaller.pkg et AutoPkg-Assets.pkg à la version. SHA256SUMS est ajouté ensuite par le workflow SHA256SUMS.
- Le workflow crée également une attestation d’artefact GitHub (preuve de compilation, signée via Sigstore) pour les trois paquets et la joint en tant que GoldenBridge.pkg.sigstore.json. La mise à jour intégrée à l’application refuse une mise à jour sans attestation valide (goldenbridge/support/attestation.py) ; le workflow vérifie donc l’attestation avec ce même code avant tout envoi (.github/scripts/verify_attestation.py) ; en cas d’échec, la compilation échoue et la version est retirée. Elle peut aussi être vérifiée manuellement avec `gh attestation verify GoldenBridge.pkg --repo organisation-arcadia/GoldenBridge --signer-workflow organisation-arcadia/GoldenBridge/.github/workflows/build-release.yml`
- Toute autre exécution (un push ou un déclenchement manuel) produit une version nightly : les paquets sont uniquement joints à l’exécution du workflow en tant qu’artefacts et sont compilés avec `--nightly-build`. Leur programme d’installation ne cherche pas de somme de contrôle publiée, qu’une nightly n’a jamais, mais avertit qu’il s’agit d’une version nightly non testée et non vérifiée
- L’étiquette de la version doit correspondre à `patcher_version` dans goldenbridge/constants.py, sinon la compilation s’arrête
- Les programmes d’installation déjà joints à la version ne sont pas modifiés. Pour les reconstruire, lancez le workflow manuellement (Actions > Build Release > Run workflow) avec l’étiquette et « Replace installers that are already attached »
- Sans secrets de signature, l’application n’est pas signée : elle ne démarrera pas sur Apple Silicon, et l’outil auxiliaire privilégié refuse une telle compilation. Pour signer avec votre certificat, exportez-le depuis Trousseaux d’accès (ou goldenbridge-signing.keychain-db) au format .p12 et ajoutez ces secrets de dépôt : `SIGNING_CERTIFICATES_P12` (résultat de `base64 -i certificates.p12`), `SIGNING_CERTIFICATES_PASSWORD` et `APPLICATION_SIGNING_IDENTITY` (par exemple `GoldenBridge Self Signed`). Facultatifs : `INSTALLER_SIGNING_IDENTITY`, ainsi que `NOTARIZATION_APPLE_ID`, `NOTARIZATION_PASSWORD` et `NOTARIZATION_TEAM_ID` pour la notarisation
