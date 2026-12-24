# FreakOut - historique des modifications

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

