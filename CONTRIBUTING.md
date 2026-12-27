# Contribuer à GoldenBridge

Merci de votre aide ! Quelques règles de base permettent de garder la base de code saine et proche du style du projet dont GoldenBridge est issu, développé par Gabriel VIENNE et Arcadia Contributors.

## Style de code

- Suivez le style de codage du projet et celui du code autour de votre modification.
- Conservez les noms propres à GoldenBridge : pas de noms d’applications, d’identifiants de bundle, de clés NVRAM ni de dossiers provenant d’autres projets (voir `.github/scripts/branding_check.py`).
- Évitez la duplication de code (WET) ; réutilisez ou étendez les fonctions utilitaires existantes.
- Gardez les PR petites et centrées sur un seul sujet.

## Portage de code depuis d’autres projets amont

Le code porté ou copié conserve son auteur d’origine dans l’historique Git : l’auteur du commit amont reste l’auteur du commit (`git cherry-pick -x`, ou `--author` avec son nom et son adresse e-mail exacts), et le message indique `Ported from <owner>/<repo>@<sha>`. Vous apparaissez comme `Co-Authored-By:`. N’utilisez jamais d’adresses e-mail factices telles que `example.com` : GitHub créditerait alors le propriétaire de cette adresse. Détails : section 8 de [AGENTS.md](AGENTS.md).

## Utilisation de l’IA

Les outils d’IA sont autorisés, pour les idées, le débogage et le code. Les règles portent sur la revue, non sur la personne qui a saisi le code :

- **Vous assumez ce que vous soumettez.** Lisez et comprenez chaque ligne, même si elle a été écrite par une IA.
- **Votre nom y figure.** Les commits réalisés avec l’IA vous ont pour auteur (ou pour validateur, pour le code porté) avec une adresse e-mail liée à votre compte GitHub, et l’IA uniquement comme ligne `Co-Authored-By:`. « C’est l’IA qui l’a écrit » ne vous décharge jamais de la responsabilité. Détails : section 9 de [AGENTS.md](AGENTS.md). Applicable aux commits à partir du 25/11/2026.
- **Testé sur du matériel réel** avant la fusion, dès que la modification touche au patchage, au démarrage ou à l’EFI. Indiquez le modèle de Mac et la version de macOS utilisés pour le test.
- **Les outils d’IA doivent suivre [AGENTS.md](AGENTS.md)** : la plupart des assistants le lisent automatiquement.
- **Aucun code vulnérable.** GoldenBridge s’exécute en tant que root : les failles de sécurité comptent comme des bogues, même lorsque la fonctionnalité fonctionne. Consultez les règles de sécurité dans AGENTS.md.
- **Chaque PR reçoit une revue humaine** avant d’être fusionnée dans `main`.

## Demandes de fusion (pull requests)

Décrivez ce qui a changé, pourquoi et comment vous avez testé. Signalez clairement les parties non testées.
