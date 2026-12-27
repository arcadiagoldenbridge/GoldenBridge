# Politique de confidentialité

GoldenBridge ne collecte ni données analytiques, ni statistiques d’utilisation, ni rapports de plantage, et n’envoie aucune information concernant votre Mac à Gabriel VIENNE et Arcadia Contributors, à ce projet ni à qui que ce soit d’autre.

Le projet dont GoldenBridge est issu, développé par Gabriel VIENNE et Arcadia Contributors, contenait un composant d’analytique et de rapport de plantage susceptible d’envoyer un UUID système haché, la version de l’application, la version de macOS, le modèle du Mac, les GPU, le fournisseur du micrologiciel et le pays défini dans Réglages Système à un serveur d’analytique. Ce composant a été entièrement retiré de GoldenBridge, ainsi que le réglage « Allow Reporting ».

Les journaux de plantage et d’erreur sont uniquement enregistrés localement sur votre Mac. Ils ne sont jamais téléversés ; si vous souhaitez en partager un, par exemple dans un ticket GitHub, vous le faites de votre propre initiative.

## Connexions réseau

GoldenBridge se connecte tout de même à Internet pour accomplir son travail, notamment pour vérifier et télécharger des mises à jour, PatcherSupportPkg, les Kernel Debug Kits, les Metallibs, les programmes d’installation de macOS et le catalogue AppleDB. Ces requêtes s’adressent à des services tels que GitHub, Apple, les catalogues de Kernel Debug Kits et de Metallibs d’Arcadia Contributors, AppleDB et Sigstore (tuf-repo-cdn.sigstore.dev, afin de vérifier qu’une mise à jour a été compilée par le workflow de publication de GoldenBridge). Comme pour tout téléchargement, ces requêtes révèlent votre adresse IP et l’agent utilisateur de l’application (qui contient la version de GoldenBridge) au serveur depuis lequel vous téléchargez, mais aucune information sur votre système n’est transmise avec elles.

Lorsque vous installez `GoldenBridge.pkg`, le programme d’installation télécharge SHA256SUMS depuis la version publiée sur GitHub afin de vérifier le paquet. Si une page de connexion Wi-Fi répond à la place, il propose d’ouvrir http://captive.apple.com/hotspot-detect.html, la page Apple de détection des portails captifs, dans votre navigateur, afin que le réseau puisse y afficher sa page de connexion. Elle n’est ouverte que si vous cliquez sur « Ouvrir la page de connexion ».
