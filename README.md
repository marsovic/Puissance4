# Puissance 4 : énumération des parties gagnées

`puissance4.c` parcourt toutes les parties possibles de Puissance 4 (grille de
7 colonnes sur 6 lignes, le joueur A commence) et retient celles qui se
terminent par un alignement de 4 pions. Il peut les écrire dans un fichier
(16 octets par partie, ou un format compact bien plus petit),
les compter, ou relire le fichier pour les afficher en clair.

## Compilation

Un seul fichier, sans dépendance, en C99 :

```sh
cc -O2 -o puissance4 puissance4.c
```

## Utilisation

```
puissance4 -c|-s|-d|-h [-n N] [-q] [-z]
```

| Option | Effet |
|--------|-------|
| `-c`   | calcule : écrit chaque partie gagnée dans `test.cod` et affiche l'enregistrement en binaire |
| `-s`   | simule : compte les parties gagnées, sans rien écrire |
| `-d`   | décode : relit `test.cod`, vérifie chaque partie et l'affiche en clair |
| `-n N` | avec `-c` ou `-s` : seulement les parties d'au plus N coups (1 à 42) |
| `-q`   | avec `-c` : pas d'affichage binaire, seul le fichier est écrit |
| `-z`   | avec `-c` : fichier au [format compact](#format-compact--z), sans affichage binaire |
| `-h`   | aide |

`-c`, `-s` et `-d` s'excluent.

**Sans `-n`, l'exploration ne se termine pas** : voir
[Combien de parties ?](#combien-de-parties-). Le mode `-c` écrit alors
jusqu'à plusieurs centaines de Mo par seconde et remplit le disque. On peut
l'arrêter avec Ctrl-C : `test.cod` contient dans ce cas le début de
l'énumération, toujours en enregistrements entiers. Avec `-z`, le fichier
grossit bien moins vite (de l'ordre du Mo par seconde), mais sans fin non
plus ; interrompu, il reste lisible : `-d` affiche le début de la liste, puis
signale un fichier incomplet.

### Exemples

```sh
$ ./puissance4 -s -n 10          # combien de parties gagnées en 10 coups ou moins ?
5405402

$ ./puissance4 -c -q -n 10       # les écrire dans test.cod (86 Mo)
5405402 parties dans test.cod

$ ./puissance4 -d | head -n 3    # les relire : gagnant, puis colonnes jouées
A 111121314
A 111121324
A 111121334

$ ./puissance4 -c -z -n 10       # les mêmes parties, au format compact
5405402 parties dans test.cod (format compact, 154365 octets)
```

Sans `-q`, `-c` affiche en plus chaque enregistrement en binaire, un par
ligne :

```
01001001 01000101 10011000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000
```

## Format d'origine : 16 octets par partie

Une suite d'enregistrements de 16 octets (128 bits, poids fort en tête),
dans l'ordre du parcours (colonnes essayées de 1 à 7) :

| Bits        | Contenu |
|-------------|---------|
| 2           | gagnant : `01` = A, `10` = B |
| 42 × 3      | colonne (1 à 7) de chaque coup, dans l'ordre ; `0` = fin de la partie |

Exemple : la partie `A 1121314` (A joue 1, B joue 1, A joue 2, …, A aligne 4
pions sur la ligne du bas) donne `01` puis `001 001 010 001 011 001 100`, soit
les octets `49 45 98` suivis de zéros.

`-d` signale par une ligne `? <octets en hexadécimal>` tout enregistrement qui
n'est pas une partie possible (coup dans une colonne pleine, alignement avant
le dernier coup, pas d'alignement final, mauvais gagnant) et sort alors avec
un code d'échec.

## Format compact (`-z`)

Avec `-c -z`, `test.cod` contient exactement les mêmes parties, dans le même
ordre, mais prend de 100 à 40 000 fois moins de place selon N (une centaine
de fois pour 8 coups, 40 000 fois pour 16 : voir le
[tableau](#combien-de-parties-) plus bas). `-d` reconnaît le
format tout seul et affiche la même liste qu'avec le format d'origine.

Deux constats rendent cela possible :

- dans l'ordre du parcours, deux parties consécutives ne diffèrent que par
  leurs derniers coups ;
- des positions différentes (à commencer par une même position atteinte par
  plusieurs ordres de coups) ont très souvent exactement les mêmes suites
  gagnées.

Le fichier décrit donc le parcours de l'arbre plutôt que les parties une à
une, et n'écrit qu'une fois chaque ensemble de suites. Après la ligne
d'en-tête `#P4z1 NN` (NN = nombre maximal de coups d'une partie), c'est une
série de quartets (demi-octets, celui de poids fort d'abord) :

| Quartet | Signification |
|---------|---------------|
| 1 à 7   | descendre : jouer dans cette colonne ; viennent ensuite les suites de la position obtenue |
| 9 à 15  | coup gagnant dans la colonne (valeur − 8) : une partie |
| 0       | fin des suites de la position courante : on remonte d'un coup |
| 8       | renvoi, juste après une descente : les suites de la position sont celles qui commencent *d* quartets avant ce 8 ; *d* suit en base 8, poids faible d'abord, le bit de poids fort de chaque quartet (valeur 8) annonçant qu'un autre chiffre suit. On remonte aussitôt, sans 0 |

Exemple, le début du fichier pour `-n 7` : les quartets `1 1 2 1 3 1 C`
descendent par les colonnes 1, 1, 2, 1, 3, 1 puis gagnent en colonne 4
(C = 12 = 8 + 4) : c'est la partie `A 1121314`. Viennent ensuite `0 2 C` : on
remonte d'un coup, on joue la colonne 2 à la place, et la colonne 4 gagne de
nouveau : `A 1121324`.

Relire le fichier, c'est suivre ces instructions : aucune règle du jeu n'est
nécessaire (le programme s'en sert quand même, pour vérifier chaque coup
relu). Le fichier se termine par le nombre de parties et une somme de
contrôle, sur 8 octets chacun : `-d` signale ainsi un fichier altéré, ou
incomplet parce que le calcul a été interrompu. Dans ce dernier cas, il
affiche tout de même le début de la liste.

Comme les suites déjà écrites ne sont pas recalculées, `-c -z` est aussi
beaucoup plus rapide que `-c` : 14 coups en une dizaine de secondes.

À savoir :

- `-c -z` n'affiche pas les parties en binaire, et utilise environ 200 Mo de
  mémoire ;
- `-d` charge le fichier compact en mémoire, puis affiche *toutes* les
  parties : un fichier de quelques dizaines de Mo en contient des dizaines de
  milliards. Utiliser par exemple `./puissance4 -d | head`.

## Combien de parties ?

Aucune partie ne peut être gagnée en moins de 7 coups. Ensuite le nombre de
parties gagnées est multiplié par 8 environ à chaque coup supplémentaire :

| `-n` | Parties gagnées (`-s`) | `test.cod`, 16 octets par partie | `test.cod` compact (`-z`) |
|-----:|-----------------------:|---------------------:|---------:|
|  7   |                 13 032 | 209 ko | 1 ko |
|  8   |                 57 462 | 919 ko | 8 ko |
|  9   |              1 144 344 | 18 Mo | 44 ko |
| 10   |              5 405 402 | 86 Mo | 154 ko |
| 11   |             72 688 154 | 1,2 Go | 753 ko |
| 12   |            381 851 800 | 6,1 Go | 2,6 Mo |
| 13   |          4 268 416 704 | 68 Go | 10 Mo |
| 14   |         24 531 602 340 | 393 Go | 32 Mo |
| 15   |        240 931 523 218 | 3,9 To | 120 Mo |
| 16   |      1 460 890 416 936 | 23 To | 584 Mo |
| 17   |     12 961 026 441 978 | 207 To | |
| 18   |     80 125 191 313 694 | 1,3 Po | |

L'affichage binaire de `-c` pèse neuf fois plus que le fichier d'origine
(145 caractères par partie) : penser à `-q`, ou à `-z`.

Une dernière remarque : la liste des parties ne dépend que de N. Le plus petit
« fichier » possible est donc de ne rien garder et de relancer le calcul ; le
format compact sert quand on veut conserver ou transmettre la liste, ou le
résultat d'un calcul long.

## Bon à savoir

- Les parties nulles (grille pleine sans alignement) ne sont ni écrites ni
  comptées.
- `-c` remplace le `test.cod` existant dans le répertoire courant.
- `-s` compte par position et non par suite de coups, en mémorisant les
  positions déjà vues ; il utilise pour cela environ 64 Mo de mémoire. Il
  s'arrête avec un message si le total dépasse 2^64.
- Toute erreur (fichier illisible, disque plein, option invalide) donne un
  message sur la sortie d'erreur et un code de retour non nul.
- Les messages du programme sont sans accents, pour s'afficher correctement
  sur n'importe quelle console.
