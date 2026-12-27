# Compiler et exécuter depuis les sources

GoldenBridge est, à la base, une application Python dotée d’une interface graphique et d’une interface en ligne de commande. Pour lancer le projet depuis les sources, il suffit donc d’invoquer le fichier `GoldenBridge-GUI.command` via Python.

Pour les développeurs souhaitant valider les modifications de la branche principale, vous pouvez utiliser ce lien : [GUI (application graphique)](https://github.com/organisation-arcadia/GoldenBridge/releases)

* **Avertissement** : les versions sans étiquette (untagged) compilées à partir du dernier commit sont des versions de GoldenBridge en cours de développement. Ces versions n’ont pas été testées, ne sont pas garanties fonctionnelles et ne sont pas garanties sûres. Elles peuvent contenir des bogues qui restent à tester. N’utilisez pas de versions sans étiquette sans une bonne raison, et ne les utilisez pas sur votre machine principale. En outre, ces binaires ne doivent pas être utilisés sans avoir d’abord consulté le [CHANGELOG](./CHANGELOG.md).

  **Ne partagez _aucun_ lien vers ces binaires** sur les forums ; veuillez ne lier que vers **ce document uniquement**.
  * De plus, ne répartagez pas ces binaires et ne téléchargez pas de binaires depuis d’autres sites. Utiliser des binaires provenant de sources non fiables constitue un risque de sécurité, car ils peuvent contenir des logiciels malveillants ou des vulnérabilités exploitables corrigées depuis longtemps.
* Les utilisateurs qui lancent de nouvelles versions du projet sans comprendre ce qui a changé et les conséquences de l’installation d’un logiciel en cours de développement risquent davantage de rendre leur installation inutilisable, car ils ne lisent pas les avertissements figurant dans le CHANGELOG. Nous souhaitons réduire ce type de situation au maximum.

## Prise en main

Pour commencer, vérifiez que Python 3.13.13 ou plus récent est installé. Vérifiez également qu’il a été téléchargé depuis la source officielle, [python.org](https://www.python.org/downloads/macos/).

* Les installations de Python préinstallées ou fournies avec Xcode ou les Xcode Command Line Tools ne sont pas prises en charge en raison de problèmes de fiabilité.

Une fois Python installé, ouvrez le Terminal et exécutez les commandes suivantes :

```sh
# Se placer dans un dossier destiné au projet
cd ~/Developer
# Cloner le projet
git clone https://github.com/organisation-arcadia/GoldenBridge
# Se placer dans le dossier du projet
cd ./GoldenBridge
# Installer les dépendances Python utilisées par le projet
pip3 install -r requirements.txt
```

Si vous rencontrez des erreurs d’installation, consultez les pistes de dépannage suivantes :

* Utilisez Python 3.13
  * Ce projet est optimisé et testé pour Python 3.13, et est compilé avec cette version.
* Utilisez des instantanés `.whl` pour installer les dépendances supplémentaires

## Exécuter GoldenBridge

Pour lancer le projet depuis les sources, il suffit de l’invoquer via python3 :

```sh
# Lancer l’interface graphique
GoldenBridge-GUI.command
```
Toutefois, pour désactiver les mises à jour automatiques, lancez l’interface graphique comme suit :
```sh
GoldenBridge-GUI.command  --disable_auto_update
```

Notez que le fichier `GoldenBridge-GUI.command` peut être exécuté aussi bien comme interface graphique que comme utilitaire en ligne de commande appelable par d’autres programmes. Si aucun argument principal n’est transmis, l’interface graphique est initialisée. Sinon, la CLI démarre :

```sh
# Lancer la CLI
python3 GoldenBridge-GUI.command --build --model iMac12,2 --verbose
```

Passez `-h` ou `--help` pour plus d’informations sur les arguments CLI pris en charge.

## Générer des binaires précompilés

L’objectif principal de la génération de binaires précompilés est de dispenser les utilisateurs d’une installation locale de Python. Pour les développeurs, l’avantage est minime, hormis l’activation du mode sombre dans l’interface graphique. Pour le développement, utilisez simplement le fichier `GoldenBridge-GUI.command` avec une installation de Python 3.

```sh
# Installer PyInstaller
pip3 install pyinstaller
# Se placer dans le dossier du projet
cd ~/Developer/GoldenBridge/
# Créer l’application basée sur pyinstaller
Build-Project.command
# Ouvrir le dossier de compilation
open ./dist/
```

Une fois terminé, vous trouverez l’application générée dans `./dist/GoldenBridge.app`, ainsi que les programmes d’installation pkg (`GoldenBridge.pkg`, `GoldenBridge-Uninstaller.pkg` et `AutoPkg-Assets-T2.pkg`) :

<img width="1032" height="548" alt="Bildschirmfoto 2026-08-11 um 11 21 14" src="https://github.com/user-attachments/assets/6a00237a-d215-454e-8f08-8b28ede347b8" />
