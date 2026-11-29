# Puissance 4 : énumération des parties gagnées

`puissance4.c` parcourt toutes les parties possibles de Puissance 4 (grille de
7 colonnes sur 6 lignes, le joueur A commence) et retient celles qui se
terminent par un alignement de 4 pions. Il peut les écrire dans un fichier
binaire compact, les compter, ou relire le fichier pour les afficher en clair.

## Compilation

Un seul fichier, sans dépendance, en C99 :

```sh
cc -O2 -o puissance4 puissance4.c
```

## Utilisation

```
puissance4 -c|-s|-d|-h [-n N] [-q]
```

| Option | Effet |
|--------|-------|
| `-c`   | calcule : écrit chaque partie gagnée dans `test.cod` et affiche l'enregistrement en binaire |
| `-s`   | simule : compte les parties gagnées, sans rien écrire |
| `-d`   | décode : relit `test.cod`, vérifie chaque partie et l'affiche en clair |
| `-n N` | avec `-c` ou `-s` : seulement les parties d'au plus N coups (1 à 42) |
| `-q`   | avec `-c` : pas d'affichage binaire, seul le fichier est écrit |
| `-h`   | aide |

`-c`, `-s` et `-d` s'excluent.

**Sans `-n`, l'exploration ne se termine pas** : voir
[Combien de parties ?](#combien-de-parties-). Le mode `-c` écrit alors
jusqu'à plusieurs centaines de Mo par seconde et remplit le disque. On peut
l'arrêter avec Ctrl-C : `test.cod` contient dans ce cas le début de
l'énumération, toujours en enregistrements entiers.

### Exemples

```sh
$ ./puissance4 -s -n 10          # combien de parties gagnées en 10 coups ou moins ?
5405402

$ ./puissance4 -c -q -n 10       # les écrire dans test.cod (86 Mo)
5405402 parties dans test.cod

$ ./puissance4 -d | head -n 3    # les relire : gagnant, puis colonnes jouées
A 1121314
A 1121324
A 1121334
```

Sans `-q`, `-c` affiche en plus chaque enregistrement en binaire, un par
ligne :

```
01001001 01000101 10011000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000
```

## Format de `test.cod`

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

## Combien de parties ?

Aucune partie ne peut être gagnée en moins de 7 coups. Ensuite le nombre de
parties gagnées est multiplié par 8 environ à chaque coup supplémentaire :

| `-n` | Parties gagnées (`-s`) | Taille de `test.cod` |
|-----:|-----------------------:|---------------------:|
|  7   |                 13 032 | 209 ko |
|  8   |                 57 462 | 919 ko |
|  9   |              1 144 344 | 18 Mo |
| 10   |              5 405 402 | 86 Mo |
| 11   |             72 688 154 | 1,2 Go |
| 12   |            381 851 800 | 6,1 Go |
| 13   |          4 268 416 704 | 68 Go |
| 14   |         24 531 602 340 | 393 Go |
| 15   |        240 931 523 218 | 3,9 To |
| 16   |      1 460 890 416 936 | 23 To |
| 17   |     12 961 026 441 978 | 207 To |
| 18   |     80 125 191 313 694 | 1,3 Po |

L'affichage binaire de `-c` pèse neuf fois plus que le fichier (145 caractères
par partie) : penser à `-q`.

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
