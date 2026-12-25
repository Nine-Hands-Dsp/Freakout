# FreakOut - historique des modifications

## 1.8.1 (25 déc. 2026)
- Une taille de fenêtre changée à la main (menu Plugin Size ou coin tiré à la souris) vaut tant que la session est ouverte, même si la fenêtre est fermée puis rouverte. Elle n'est plus enregistrée : à la réouverture du projet, la fenêtre est à la taille par défaut.

## 1.8.0 (25 déc. 2026)
- La fenêtre s'ouvre tout de suite à la bonne taille : la taille par défaut choisie, jamais une autre avant.
- Une taille changée dans une fenêtre (menu Plugin Size ou coin tiré à la souris) est gardée, à la taille exacte, et enregistrée avec le projet.
- Default Size : une taille par défaut pour ce plugin (This Plugin) ou pour tous les plugins NINE HANDS | DSP (All My Plugins). Le dernier choix gagne : il s'applique à toutes les fenêtres, dans tous les projets.
- Un preset rappelé ou une annulation ne change jamais la taille d'une fenêtre.

## 1.7.0 (25 déc. 2026)
- Presets dans un dossier : Load User Preset, Save User Preset et Preset Folder (clic sur la barre de presets ou clic droit) enregistrent et chargent autant de presets que voulu dans le dossier choisi, sous-dossiers compris. Un dossier par pédale, ou un seul pour toutes les pédales.
- Les anciens presets User 1 à 9 sont repris automatiquement dans ce dossier.
- Barre de presets : les flèches ◀ ▶ restent toujours affichées, même pendant un réglage, et parcourent les presets d'usine puis ceux du dossier.
- Le menu des presets s'ouvre centré sur la barre.
- L'écran des presets n'est plus jamais vide : le nom du preset reste affiché, suivi de « * » dès qu'un réglage a changé.
- Taille par défaut de la fenêtre : elle est gardée dans tous les cas (projet rouvert, chaîne ou preset rappelé), et les fenêtres déjà ouvertes la suivent.
- Menus communs avec une majuscule à chaque mot.

## 1.6.1 (24 déc. 2026)

Tirés, vibrato, tige
- Le suivi anticipe le mouvement de la main : le larsen reste collé à la note pendant le geste au lieu d'arriver en retard. Écart de justesse réduit de moitié environ sur un vibrato large (17 à 9 cents) et sur un tiré avec vibrato au sommet (11 à 6,5 cents).
- Tige de vibrato : 250 cents à 7 Hz suivis 83 % du temps (55 % avant) ; un plongeon d'une octave ne relance plus le larsen.
- Un tiré ou un coup de tige n'est plus pris pour un changement de note.

Trémolo au médiator
- Rejouer la même note pendant son sustain ne remet plus le larsen à zéro : il reste à son niveau, à 8, 11 ou 14 coups par seconde.
- Trémolo dès l'attaque : le larsen monte sans attendre une note tenue.
- À chaque coup de médiator, le larsen rejoint la corde en douceur au lieu de sauter.
- Cordes étouffées jouées vite (palm mute) : le larsen repart de bas à chaque coup.

## 1.6.0 (24 déc. 2026)

Suivi de note
- Nouveau moteur de détection : le larsen part sur la bonne note environ 17 ms après l'attaque dans les médiums (38 ms avant), 40 ms sur les cordes graves (47 ms avant). Suivi à partir de 25 Hz.
- Accords : un power chord ou un accord complet est reconnu et c'est sa fondamentale qui larsène. Avant, le larsen partait le plus souvent sur une fausse note ou ne partait pas.
- Guitare faible ou micros peu puissants : les notes ne sont plus ignorées.
- Notes jouées sur une corde qui sonne encore : la nouvelle note est isolée de l'ancienne.
- Un bruit de main ou de frette sur une note tenue ne relance plus le larsen.
- À 44,1 kHz et 192 kHz, certaines notes ne déclenchaient pas le larsen : corrigé.
- La ronflette en fin de note n'est plus prise pour une note.

Son
- Plus de clic quand une nouvelle note remplace un larsen en cours.
- Vibrato et tirés suivis de plus près (écart de justesse réduit de 25 à 45 %).
- Corde étouffée : le larsen s'arrête plus vite (environ 130 ms au lieu de 200 ms).
- ONSET agit en direct pendant la montée du larsen.
- Limiteur sans distorsion et harmoniques sans repliement dans l'aigu.
- NAT LOW / NAT HI : les partiels sont mesurés jusqu'à 8 kHz (3 kHz avant), le passage d'une harmonique à l'autre est plus progressif.
- MOMENTARY ON + DRY OFF : la guitare reste muette tant que le footswitch est relâché, comme sur la pédale d'origine.
- Charge processeur divisée par 2,5 environ.

Pédale d'expression
- Nouveau réglage Amp proximity (clic droit > Settings, automatisable, MIDI Learn) : distance entre la guitare et l'ampli. En reculant, le larsen monte moins vite, change d'harmonique en NAT, puis s'éteint ; il repart quand on se rapproche. À 100 % (par défaut), rien ne change. Course de la pédale inversable.
- Footswitch et pédales MIDI appliqués à l'échantillon près, sans attendre la fenêtre du plugin.

Écran
- La ligne d'état et l'affichage du larsen ne se superposent plus ; l'affichage ne clignote plus entre deux notes rapides ; le nom du preset ne reste plus coloré après un message MIDI.

## 1.5.2 (20 déc. 2026)
- Nom de fabricant « Nine Hands DSP » au lieu de « NINE HANDS | DSP » : REAPER range désormais le plugin dans le dossier « Nine Hands DSP » (il coupait l'ancien nom au « | » et affichait « NINE HANDS »). Les projets existants retrouvent le plugin normalement.

## 1.5.1 (30 nov. 2026)
- Taille de la fenetre : a chaque ouverture d'un projet, d'une chaine ou d'un preset, la fenetre s'ouvre a la taille par defaut choisie (clic droit > Plugin size > Default size). Une taille choisie pour une seule fenetre reste valable jusqu'a la fermeture de REAPER.

