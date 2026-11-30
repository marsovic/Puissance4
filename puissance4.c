/*
 * puissance4.c - énumération exhaustive des parties gagnées de Puissance 4.
 *
 * Parcourt en profondeur toutes les parties possibles (grille de 7 colonnes
 * sur 6 lignes, le joueur A commence, colonnes essayées de 1 à 7) et retient
 * celles qui se terminent par un alignement de 4 pions.
 *
 *   -c     calcule : écrit chaque partie gagnée dans test.cod et affiche
 *          l'enregistrement en binaire sur la sortie standard
 *   -s     simule  : compte les parties gagnées, sans toucher à test.cod
 *   -d     décode  : relit test.cod, vérifie chaque partie et l'affiche en
 *          clair, par exemple "A 4455667" (gagnant, puis colonnes jouées)
 *   -n N   avec -c ou -s : seulement les parties d'au plus N coups (1 à 42)
 *   -q     avec -c : pas d'affichage binaire (seul le fichier est écrit)
 *   -z     avec -c : fichier au format compact, bien plus petit, et sans
 *          affichage ; -d relit les deux formats
 *   -h     aide
 *
 * Les parties nulles (grille pleine sans alignement) ne sont ni écrites ni
 * comptées.
 *
 * Format de test.cod : une suite d'enregistrements de 16 octets (128 bits,
 * poids fort en tête) :
 *      2 bits      gagnant : 01 = A, 10 = B
 *     42 x 3 bits  colonne (1 à 7) de chaque coup, dans l'ordre ; 0 = fin
 * Le format compact de -z est décrit plus bas, avec le code qui l'écrit.
 *
 * ATTENTION : sans -n, l'exploration complète est hors de portée (le nombre
 * de parties est astronomique). Le mode -c écrit alors jusqu'à plusieurs
 * centaines de Mo par seconde et ne s'arrête que lorsque le disque est plein
 * (avec -z, le fichier grossit beaucoup moins vite, mais sans fin non plus).
 *
 * Compilation : cc -O2 -o puissance4 puissance4.c        (C99 ou plus récent)
 *
 * Les messages affichés sont volontairement sans accents, pour rester
 * lisibles quelle que soit la console.
 */
#define _FILE_OFFSET_BITS 64    /* test.cod > 2 Go sur un système 32 bits */

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    COLONNES = 7,
    LIGNES = 6,
    CASES = COLONNES * LIGNES,          /* 42 : nombre maximal de coups */
    PAS = LIGNES + 1,                   /* bits réservés par colonne */
    TAILLE_ENREG = 16,                  /* octets par partie dans le fichier */
    TAILLE_LIGNE = TAILLE_ENREG * 9 + 1,/* affichage binaire d'une partie */
    NB_TAMPON = 4096                    /* parties accumulées avant écriture */
};

#define FICHIER "test.cod"

/*
 * La grille est représentée par des masques de 64 bits : la case (colonne c,
 * ligne l) est le bit c * PAS + l, la ligne 0 étant celle du bas. Chaque
 * colonne occupe donc 7 bits alors qu'elle n'a que 6 cases : le 7e bit, qui
 * reste toujours à 0, sert de garde et empêche un alignement de "déborder"
 * d'une colonne sur la suivante lors des décalages.
 */
#define BIT(c, l)   (UINT64_C(1) << ((c) * PAS + (l)))
#define COLONNE(c)  (((UINT64_C(1) << LIGNES) - 1) << ((c) * PAS))
#define BAS         (BIT(0, 0) | BIT(1, 0) | BIT(2, 0) | BIT(3, 0) | \
                     BIT(4, 0) | BIT(5, 0) | BIT(6, 0))
/* les 42 cases : multiplier BAS par 111111b recopie 6 bits par colonne */
#define GRILLE      (BAS * ((UINT64_C(1) << LIGNES) - 1))

/* option -n ; à la relecture d'un fichier compact, le NN de son en-tête */
static int max_coups = CASES;
static bool affichage = true;           /* option -q */
static bool compact = false;            /* option -z */

/*
 * Contribution du coup numéro i (0 à 41) joué en colonne c aux deux moitiés
 * de l'enregistrement de 128 bits. Les tables évitent de recalculer les
 * décalages (et le coup à cheval sur les deux moitiés) à chaque nœud.
 */
static uint64_t cle_haut[CASES][COLONNES];
static uint64_t cle_bas[CASES][COLONNES];
#define GAGNANT(i)  (UINT64_C(1) << (62 + ((i) & 1)))   /* 01 = A, 10 = B */

static char binaire[256][9];            /* "01000001 " pour chaque octet */

static FILE *fichier;
static unsigned char tampon[NB_TAMPON * TAILLE_ENREG];
static char lignes[NB_TAMPON * TAILLE_LIGNE];
static size_t en_attente;               /* parties présentes dans les tampons */
static uint64_t nb_parties;

static void initialiser_tables(void)
{
    for (int i = 0; i < CASES; i++) {
        const int decalage = 3 * (CASES - 1 - i);       /* dans les 128 bits */
        for (int c = 0; c < COLONNES; c++) {
            const uint64_t v = (uint64_t)c + 1;
            if (decalage >= 64) {
                cle_haut[i][c] = v << (decalage - 64);
            } else {
                cle_bas[i][c] = v << decalage;
                if (decalage > 61)                      /* coup à cheval */
                    cle_haut[i][c] = v >> (64 - decalage);
            }
        }
    }
    for (int o = 0; o < 256; o++) {
        for (int b = 0; b < 8; b++)
            binaire[o][b] = (char)('0' + ((o >> (7 - b)) & 1));
        binaire[o][8] = ' ';
    }
}

/*
 * Cases où le joueur dont les pions sont `p` complèterait un alignement de 4
 * (les trois autres cases de la ligne lui appartiennent déjà). Verticalement,
 * seule la case posée sur trois pions empilés est signalée : c'est la seule
 * qu'on puisse jouer. Le résultat peut contenir des bits hors grille ou déjà
 * occupés : il n'a de sens que masqué par les cases jouables.
 */
static inline uint64_t cases_gagnantes(uint64_t p)
{
    /* vertical : trois pions empilés, la case du dessus gagne */
    uint64_t g = (p << 1) & (p << 2) & (p << 3);

    /* horizontal (PAS), diagonale descendante (PAS - 1), montante (PAS + 1) */
    for (int d = PAS - 1; d <= PAS + 1; d++) {
        uint64_t paire = (p << d) & (p << 2 * d);       /* XX. (2 à gauche) */
        g |= paire & (p << 3 * d);                      /* XXX.         */
        g |= paire & (p >> d);                          /* XX.X         */
        paire = (p >> d) & (p >> 2 * d);                /* .XX (2 à droite) */
        g |= paire & (p << d);                          /* X.XX         */
        g |= paire & (p >> 3 * d);                      /* .XXX         */
    }
    return g;
}

static void erreur_fatale(const char *quoi)
{
    perror(quoi);
    exit(EXIT_FAILURE);
}

/* Écrit les parties en attente : fichier d'abord, affichage ensuite. */
static void vider(void)
{
    if (fwrite(tampon, TAILLE_ENREG, en_attente, fichier) != en_attente)
        erreur_fatale(FICHIER);
    if (affichage &&
        fwrite(lignes, TAILLE_LIGNE, en_attente, stdout) != en_attente)
        erreur_fatale("sortie standard");
    en_attente = 0;
}

/* Ajoute une partie gagnée (les 128 bits de son enregistrement). */
static void emettre(uint64_t haut, uint64_t bas)
{
    unsigned char *e = tampon + en_attente * TAILLE_ENREG;

    for (int i = 0; i < 8; i++) {
        e[i] = (unsigned char)(haut >> (56 - 8 * i));
        e[8 + i] = (unsigned char)(bas >> (56 - 8 * i));
    }
    if (affichage) {
        char *l = lignes + en_attente * TAILLE_LIGNE;

        for (int i = 0; i < TAILLE_ENREG; i++)
            memcpy(l + 9 * i, binaire[e[i]], 9);
        l[TAILLE_LIGNE - 1] = '\n';
    }
    nb_parties++;
    if (++en_attente == NB_TAMPON)
        vider();
}

/*
 * Mode -c. `joueur` : pions du joueur qui va jouer ; `pions` : tous les pions
 * posés ; `coup` : numéro (0 à 41) du coup à jouer ; `haut`/`bas` : les coups
 * déjà joués, au format de l'enregistrement. Aucun des deux joueurs n'a
 * d'alignement en entrant ici : une partie s'arrête au premier.
 */
static void explorer(uint64_t joueur, uint64_t pions, int coup,
                     uint64_t haut, uint64_t bas)
{
    /* au plus une case jouable par colonne (aucune si elle est pleine) */
    const uint64_t jouables = (pions + BAS) & GRILLE;
    const uint64_t gagnantes = cases_gagnantes(joueur) & jouables;
    /* au dernier coup autorisé, seuls les coups gagnants comptent */
    uint64_t a_jouer = (coup + 1 < max_coups) ? jouables : gagnantes;

    /* on s'arrête dès qu'il ne reste rien à essayer, souvent avant la fin */
    for (int c = 0; a_jouer != 0; c++) {
        const uint64_t bit = a_jouer & COLONNE(c);

        if (bit == 0)
            continue;
        a_jouer ^= bit;
        if (bit & gagnantes)
            emettre(haut | cle_haut[coup][c] | GAGNANT(coup),
                    bas | cle_bas[coup][c]);
        else
            explorer(pions ^ joueur, pions | bit, coup + 1,
                     haut | cle_haut[coup][c], bas | cle_bas[coup][c]);
    }
}

/*
 * Mode -s : on compte les parties gagnées sans les énumérer une à une.
 *
 * Le nombre de parties gagnées à partir d'une position ne dépend que de cette
 * position, pas de l'ordre des coups qui y ont mené, et il est le même pour
 * la position symétrique (colonnes inversées). On le mémorise donc dans une
 * table de hachage : une position déjà rencontrée n'est pas redéveloppée,
 * alors que le mode -c repasse par elle une fois par ordre de coups possible.
 *
 * Chaque case de la table contient deux entrées. La position qu'on vient de
 * calculer y est toujours rangée : en première entrée si elle a au moins
 * autant de coups devant elle que celle qui s'y trouve (qui descend alors en
 * seconde), sinon en seconde. La première entrée garde ainsi la position la
 * plus coûteuse à recalculer ; une position chassée de la table sera
 * simplement recalculée.
 */
typedef struct {
    uint64_t cle;       /* identifiant de la position, et nombre de coups
                           restants dans les bits 56 et plus ; 0 = libre */
    uint64_t total;     /* parties gagnées à partir de cette position */
} Memo;

enum { BITS_MEMO = 21 };                        /* 2^21 cases = 64 Mo */
static Memo (*memo)[2];                         /* allouée par simuler() */

/*
 * Identifiant unique d'une position : dans chaque colonne, un bit marque le
 * dessus de la pile et les bits situés dessous sont les pions du joueur qui
 * va jouer. De deux positions symétriques on garde le plus petit identifiant.
 */
static inline uint64_t identifiant(uint64_t joueur, uint64_t pions)
{
    const uint64_t id = (pions + BAS) | joueur;
    uint64_t sym = 0;

    for (int c = 0; c < COLONNES; c++)
        sym |= ((id >> (c * PAS)) & 0x7F) << ((COLONNES - 1 - c) * PAS);
    return id < sym ? id : sym;
}

static uint64_t ajouter(uint64_t a, uint64_t b)
{
    if (a + b < a) {
        fprintf(stderr, "plus de 2^64 parties : total hors limites\n");
        exit(EXIT_FAILURE);
    }
    return a + b;
}

static uint64_t compter(uint64_t joueur, uint64_t pions, int coup)
{
    const uint64_t jouables = (pions + BAS) & GRILLE;
    const uint64_t gagnantes = cases_gagnantes(joueur) & jouables;
    const int reste = max_coups - coup;         /* coups encore autorisés */
    uint64_t total = 0;
    uint64_t cle = 0;
    Memo *m = NULL;

    for (uint64_t g = gagnantes; g != 0; g &= g - 1)
        total++;                                /* victoires immédiates */
    if (reste == 1)
        return total;

    /*
     * Trop près de la fin, recalculer coûte moins cher que consulter. Sinon :
     * `reste` (qui se déduit de la position) n'est ajouté à la clé que pour
     * servir de priorité au remplacement ; la multiplication par 2^64 divisé
     * par le nombre d'or mélange les bits, et ceux de poids fort donnent le
     * numéro de case.
     */
    if (reste > 2) {
        cle = identifiant(joueur, pions) | (uint64_t)reste << 56;
        m = memo[(cle * UINT64_C(0x9E3779B97F4A7C15)) >> (64 - BITS_MEMO)];
        if (m[0].cle == cle)
            return m[0].total;
        if (m[1].cle == cle)
            return m[1].total;
    }

    for (uint64_t r = jouables ^ gagnantes; r != 0; r &= r - 1)
        total = ajouter(total, compter(pions ^ joueur, pions | (r & (0 - r)),
                                       coup + 1));

    if (m != NULL) {
        if (reste >= (int)(m[0].cle >> 56)) {
            m[1] = m[0];
            m[0].cle = cle;
            m[0].total = total;
        } else {
            m[1].cle = cle;
            m[1].total = total;
        }
    }
    return total;
}

/*
 * Format compact (option -z).
 *
 * Dans l'ordre du parcours, deux parties consécutives ne diffèrent que par
 * leurs derniers coups ; et des positions différentes (à commencer par une
 * même position atteinte par plusieurs ordres de coups) ont très souvent
 * exactement les mêmes suites gagnées. Le fichier décrit donc le parcours de
 * l'arbre plutôt que les parties une à une, et n'écrit qu'une fois chaque
 * ensemble de suites. C'est une série de quartets (demi-octets, celui de
 * poids fort d'abord) :
 *      1 à 7    descendre : jouer dans cette colonne ; viennent ensuite les
 *               suites de la position obtenue
 *      9 à 15   coup gagnant dans la colonne (valeur - 8) : une partie
 *      0        fin des suites de la position courante : on remonte
 *      8        renvoi, juste après une descente : les suites de la position
 *               sont celles qui commencent d quartets avant ce 8 ; d suit en
 *               base 8, poids faible d'abord, le bit de poids fort de chaque
 *               quartet (valeur 8) annonçant qu'un autre chiffre suit. On
 *               remonte aussitôt, sans 0.
 * Relire, c'est suivre ces instructions : aucune règle du jeu n'est
 * nécessaire. Le fichier commence par la ligne "#P4z1 NN" (NN = nombre
 * maximal de coups d'une partie). Après le 0 qui clôt la position de départ
 * (et un quartet nul s'il en faut un pour finir l'octet) viennent le nombre
 * de parties puis une somme de contrôle de tout ce qui précède, sur 8 octets
 * chacun, poids fort en tête. Un fichier sans cette fin est incomplet.
 */
#define ENTETE "#P4z1 "
enum {
    TAILLE_ENTETE = 9,                  /* "#P4z1 NN\n" */
    TAILLE_FIN = 16,                    /* nombre de parties + somme */
    HORIZON = 12,                       /* voir ecrire() */
    BITS_POSITIONS = 20,                /* 2^20 cases de 2 x 32 octets */
    BITS_SUITES = 22                    /* 2^22 entrées de 32 octets */
};

/*
 * Signature d'un ensemble de suites : deux hachages de 64 bits indépendants,
 * calculés à partir des coups gagnants et des signatures des positions
 * filles. Deux positions de même signature sont tenues pour avoir les mêmes
 * suites : une rencontre fortuite est de l'ordre d'une chance sur 2^128 par
 * paire, et une comparaison exacte n'en a trouvé aucune jusqu'à 16 coups.
 * {0, 0} signifie "aucune partie gagnée".
 */
typedef struct {
    uint64_t a, b;
} Signature;

static const Signature AUCUNE = {0, 0};
static const Signature DEPART = {UINT64_C(0x243F6A8885A308D3),
                                 UINT64_C(0x13198A2E03707344)};
static const Signature GAGNE = {1, 1};  /* "position fille" d'un coup gagnant */

static uint64_t brasser1(uint64_t x)
{
    x ^= x >> 30;
    x *= UINT64_C(0xBF58476D1CE4E5B9);
    x ^= x >> 27;
    x *= UINT64_C(0x94D049BB133111EB);
    return x ^ (x >> 31);
}

static uint64_t brasser2(uint64_t x)
{
    x ^= x >> 33;
    x *= UINT64_C(0xFF51AFD7ED558CCD);
    x ^= x >> 33;
    x *= UINT64_C(0xC4CEB9FE1A85EC53);
    return x ^ (x >> 33);
}

/*
 * Ajoute à une signature en construction la colonne c et la signature de ce
 * qu'elle contient. L'état est brassé AVANT d'y mêler la fille, et sceller()
 * transforme l'état final : sans ces deux précautions, des arbres différents
 * mais bâtis avec les mêmes morceaux recevraient la même signature.
 */
static Signature melanger(Signature s, int c, Signature fille)
{
    s.a = brasser1(s.a + (uint64_t)(c + 1)) ^ fille.a;
    s.b = brasser2(s.b ^ (uint64_t)(c + 1)) + fille.b;
    return s;
}

static Signature sceller(Signature s)
{
    s.a = brasser2(s.a);
    s.b = brasser1(s.b);
    return s;
}

typedef struct {
    uint64_t cle;       /* position et coups restants ; sans la symétrie
                           de Memo : le miroir n'a pas les mêmes suites */
    uint64_t total;     /* parties gagnées à partir de cette position */
    Signature suites;   /* signature de ces parties */
} Position;

typedef struct {
    Signature suites;   /* ce qui est écrit dans le fichier... */
    uint64_t debut;     /* ...à partir de ce quartet... */
    uint64_t longueur;  /* ...sur tant de quartets (0 = entrée libre) */
} Suites;

/* les deux tables sont allouées par allouer_tables() */
static Position (*positions)[2];
static Suites *deja_ecrites;
static uint64_t nb_quartets;            /* quartets écrits jusqu'ici */
static uint64_t nb_vides;               /* descentes écrites pour rien */
static uint64_t somme = UINT64_C(0xCBF29CE484222325);   /* FNV-1a, 64 bits */

static uint64_t cle_position(uint64_t joueur, uint64_t pions, int reste)
{
    return ((pions + BAS) | joueur) | (uint64_t)reste << 56;
}

static Position *case_de(uint64_t cle)
{
    return positions[(cle * UINT64_C(0x9E3779B97F4A7C15))
                     >> (64 - BITS_POSITIONS)];
}

static const Position *trouver(uint64_t cle)
{
    const Position *m = case_de(cle);

    return m[0].cle == cle ? &m[0] : m[1].cle == cle ? &m[1] : NULL;
}

static void retenir(uint64_t cle, uint64_t total, Signature suites)
{
    Position *m = case_de(cle);

    if (m[0].cle == cle || m[1].cle == cle)
        return;                                 /* déjà rangée */
    if ((cle >> 56) >= (m[0].cle >> 56))        /* même règle que compter() */
        m[1] = m[0];
    else
        m++;
    m->cle = cle;
    m->total = total;
    m->suites = suites;
}

/*
 * Parcours muet : compte les parties gagnées à partir d'une position et
 * calcule la signature de leur ensemble, sans rien écrire.
 */
static uint64_t signer(uint64_t joueur, uint64_t pions, int coup,
                       Signature *suites)
{
    const uint64_t jouables = (pions + BAS) & GRILLE;
    const uint64_t gagnantes = cases_gagnantes(joueur) & jouables;
    const int reste = max_coups - coup;         /* coups encore autorisés */
    const uint64_t cle = cle_position(joueur, pions, reste);
    uint64_t a_jouer = (reste > 1) ? jouables : gagnantes;
    uint64_t total = 0;
    Signature s = DEPART;

    if (reste > 2) {
        const Position *m = trouver(cle);

        if (m != NULL) {
            *suites = m->suites;
            return m->total;
        }
    }
    for (int c = 0; a_jouer != 0; c++) {
        const uint64_t bit = a_jouer & COLONNE(c);
        Signature fille = GAGNE;
        uint64_t n = 1;

        if (bit == 0)
            continue;
        a_jouer ^= bit;
        if ((bit & gagnantes) == 0)
            n = signer(pions ^ joueur, pions | bit, coup + 1, &fille);
        if (n != 0) {
            s = melanger(s, c, fille);
            total = ajouter(total, n);
        }
    }
    s = (total == 0) ? AUCUNE : sceller(s);
    if (reste > 2)
        retenir(cle, total, s);
    *suites = s;
    return total;
}

static Suites *case_suites(Signature suites)
{
    return &deja_ecrites[(suites.a * UINT64_C(0x9E3779B97F4A7C15))
                         >> (64 - BITS_SUITES)];
}

/* Écrit des octets dans le fichier compact et les ajoute à la somme. */
static void ecrire_octets(const unsigned char *octets, size_t n)
{
    for (size_t i = 0; i < n; i++)
        somme = (somme ^ octets[i]) * UINT64_C(0x100000001B3);
    if (fwrite(octets, 1, n, fichier) != n)
        erreur_fatale(FICHIER);
}

/* Ajoute un quartet au fichier (on réutilise le tampon du format d'origine). */
static void quartet(unsigned q)
{
    const size_t i = (size_t)(nb_quartets / 2 % sizeof tampon);

    if (nb_quartets++ % 2 == 0) {
        tampon[i] = (unsigned char)(q << 4);
    } else {
        tampon[i] |= (unsigned char)q;
        if (i + 1 == sizeof tampon)
            ecrire_octets(tampon, sizeof tampon);
    }
}

/*
 * Si des suites de cette signature sont déjà dans le fichier, et si un
 * renvoi est plus court qu'elles, écrit ce renvoi et répond vrai.
 */
static bool renvoyer(Signature suites)
{
    const Suites *e = case_suites(suites);
    uint64_t d = nb_quartets - e->debut;
    uint64_t cout = 1;

    if (e->suites.a != suites.a || e->suites.b != suites.b)
        return false;
    for (uint64_t x = d; x != 0; x >>= 3)
        cout++;
    if (cout >= e->longueur)
        return false;
    quartet(8);
    do {
        quartet((unsigned)(d & 7) | (d > 7 ? 8u : 0u));
        d >>= 3;
    } while (d != 0);
    return true;
}

/*
 * Mode -c -z : écrit les suites d'une position, puis le 0 qui les termine.
 * Avant d'écrire une position fille on calcule sa signature : cela dit si
 * elle mène à des parties (sinon on la saute) et si ses suites sont déjà
 * dans le fichier (on y renvoie). Au-dessus de HORIZON coups restants, ce
 * calcul préalable serait trop long : on se contente de ce que la table des
 * positions connaît déjà, et l'écriture commence ainsi tout de suite. Il
 * arrive alors qu'on descende pour rien, vers une position sans suite : les
 * suites qui contiennent une telle descente ne sont pas proposées aux
 * renvois, car elle peut être impossible à rejouer depuis une autre position.
 * Un horizon plus bas donnerait un fichier tout aussi juste, mais plus gros
 * (aucune perte mesurée à partir de 10, le double à 3).
 */
static uint64_t ecrire(uint64_t joueur, uint64_t pions, int coup,
                       Signature *suites)
{
    const uint64_t jouables = (pions + BAS) & GRILLE;
    const uint64_t gagnantes = cases_gagnantes(joueur) & jouables;
    const int reste = max_coups - coup;
    const uint64_t debut = nb_quartets;
    const uint64_t vides = nb_vides;
    uint64_t a_jouer = (reste > 1) ? jouables : gagnantes;
    uint64_t total = 0;
    Signature s = DEPART;

    for (int c = 0; a_jouer != 0; c++) {
        const uint64_t bit = a_jouer & COLONNE(c);
        Signature fille = GAGNE;
        uint64_t n = 1;

        if (bit == 0)
            continue;
        a_jouer ^= bit;
        if (bit & gagnantes) {
            quartet((unsigned)c + 9);
        } else {
            const uint64_t autre = pions ^ joueur, apres = pions | bit;
            const Position *m = NULL;
            bool connue = true;

            if (reste - 1 <= HORIZON) {
                n = signer(autre, apres, coup + 1, &fille);
            } else if ((m = trouver(cle_position(autre, apres,
                                                 reste - 1))) != NULL) {
                n = m->total;
                fille = m->suites;
            } else {
                connue = false;
            }
            if (connue && n == 0)
                continue;               /* aucune partie par là */
            quartet((unsigned)c + 1);
            if (!connue || !renvoyer(fille))
                n = ecrire(autre, apres, coup + 1, &fille);
            if (n == 0)
                nb_vides++;             /* descente écrite pour rien */
        }
        if (n != 0) {
            s = melanger(s, c, fille);
            total = ajouter(total, n);
        }
    }
    quartet(0);

    if (total == 0) {
        s = AUCUNE;
    } else {
        s = sceller(s);
        /* à proposer aux renvois, sauf si un renvoi (2 quartets au moins)
           ne serait pas plus court, ou s'il y a une descente pour rien */
        if (nb_quartets - debut > 2 && nb_vides == vides) {
            Suites *e = case_suites(s);

            e->suites = s;
            e->debut = debut;
            e->longueur = nb_quartets - debut;
        }
    }
    if (reste > 2)
        retenir(cle_position(joueur, pions, reste), total, s);
    *suites = s;
    return total;
}

static void allouer_tables(void)
{
    positions = calloc((size_t)1 << BITS_POSITIONS, sizeof *positions);
    deja_ecrites = calloc((size_t)1 << BITS_SUITES, sizeof *deja_ecrites);
    if (positions == NULL || deja_ecrites == NULL) {
        fprintf(stderr, "memoire insuffisante pour -z (%d Mo)\n",
                (int)((((size_t)1 << BITS_POSITIONS) * sizeof *positions +
                       ((size_t)1 << BITS_SUITES) * sizeof *deja_ecrites)
                      >> 20));
        exit(EXIT_FAILURE);
    }
}

/* Écrit tout le fichier compact ; renvoie le nombre de parties. */
static uint64_t ecrire_compact(void)
{
    unsigned char octets[TAILLE_FIN];
    Signature s;
    uint64_t total;

    sprintf((char *)octets, ENTETE "%02d\n", max_coups);
    ecrire_octets(octets, TAILLE_ENTETE);

    total = ecrire(0, 0, 0, &s);        /* son 0 final marque la fin */
    if (nb_quartets % 2 != 0)
        quartet(0);                     /* pour finir sur un octet entier */
    ecrire_octets(tampon, (size_t)(nb_quartets / 2 % sizeof tampon));
    for (int i = 0; i < 8; i++)
        octets[i] = (unsigned char)(total >> (56 - 8 * i));
    ecrire_octets(octets, 8);
    for (int i = 0; i < 8; i++)
        octets[i] = (unsigned char)(somme >> (56 - 8 * i));
    if (fwrite(octets, 1, 8, fichier) != 8)
        erreur_fatale(FICHIER);
    free(positions);
    free(deja_ecrites);
    return total;
}

static int calculer(void)
{
#ifdef EBADF
    /*
     * Si la sortie standard est fermée (">&-"), fopen() récupèrerait son
     * descripteur et l'affichage binaire irait s'écrire dans le fichier.
     */
    errno = 0;
    if (affichage && ftell(stdout) == -1L && errno == EBADF)
        erreur_fatale("sortie standard");
#endif
    if (compact)
        allouer_tables();               /* avant de toucher au fichier */
    /*
     * Comme la version d'origine, on supprime d'abord l'ancien fichier :
     * avec "-c > test.cod", l'affichage ne se mélange alors pas aux parties.
     */
    remove(FICHIER);
    fichier = fopen(FICHIER, "wb");
    if (fichier == NULL)
        erreur_fatale(FICHIER);
    /* pas de tampon stdio : chaque écriture porte sur des parties entières */
    setvbuf(fichier, NULL, _IONBF, 0);

    if (compact) {
        nb_parties = ecrire_compact();
    } else {
        explorer(0, 0, 0, 0, 0);
        vider();
    }
    if (fclose(fichier) != 0)
        erreur_fatale(FICHIER);
    if (fflush(stdout) != 0)            /* l'affichage, puis le bilan */
        erreur_fatale("sortie standard");
    if (compact)
        fprintf(stderr, "%" PRIu64 " parties dans %s (format compact, %"
                PRIu64 " octets)\n", nb_parties, FICHIER,
                TAILLE_ENTETE + nb_quartets / 2 + TAILLE_FIN);
    else
        fprintf(stderr, "%" PRIu64 " parties dans %s\n", nb_parties, FICHIER);
    return EXIT_SUCCESS;
}

static int simuler(void)
{
    const size_t cases = (size_t)1 << BITS_MEMO;
    uint64_t total;

    memo = calloc(cases, sizeof *memo);
    if (memo == NULL) {
        fprintf(stderr, "memoire insuffisante pour -s (%d Mo)\n",
                (int)(cases * sizeof *memo >> 20));
        return EXIT_FAILURE;
    }
    total = compter(0, 0, 0);
    free(memo);
    printf("%" PRIu64 "\n", total);
    return EXIT_SUCCESS;
}

/* Coup numéro i (0 à 41) d'un enregistrement : 3 bits, après le gagnant. */
static unsigned coup_enregistre(const unsigned char *e, int i)
{
    const int bit = 2 + 3 * i;                  /* depuis le poids fort */
    const int octet = bit / 8;
    unsigned v = (unsigned)e[octet] << 8;

    if (octet + 1 < TAILLE_ENREG)
        v |= e[octet + 1];
    return (v >> (13 - bit % 8)) & 7;
}

/*
 * Rejoue une partie décodée (colonnes '1' à '7') : chaque coup doit être
 * possible, et seul le dernier doit créer un alignement.
 */
static bool partie_possible(const char *coups, int n)
{
    uint64_t joueur = 0, pions = 0;

    for (int i = 0; i < n; i++) {
        const uint64_t jouables = (pions + BAS) & GRILLE;
        const uint64_t bit = jouables & COLONNE(coups[i] - '1');
        const bool gagne = (cases_gagnantes(joueur) & bit) != 0;

        if (bit == 0 || gagne != (i == n - 1))
            return false;
        joueur ^= pions;                        /* à l'autre de jouer */
        pions |= bit;
    }
    return n > 0;
}

/* Lecture du format compact : tout le fichier est chargé en mémoire. */
static const unsigned char *flux;       /* les quartets, après l'en-tête */
static uint64_t nb_lues;                /* parties affichées */
static bool suites_closes;              /* le dernier developper() a vu son 0 */
static char ligne[CASES + 3] = "A ";    /* "A 4455667\n" */

static unsigned quartet_lu(uint64_t i)
{
    return (flux[i / 2] >> (i % 2 ? 0 : 4)) & 15u;
}

static void altere(void)
{
    fflush(stdout);
    fprintf(stderr, "%s : fichier compact altere, arret apres %" PRIu64
            " parties\n", FICHIER, nb_lues);
    exit(EXIT_FAILURE);
}

/*
 * Affiche les parties qui passent par une position. Ses suites commencent au
 * quartet numéro `pos` et doivent se terminer avant `limite` ; la fonction
 * renvoie le numéro du quartet qui les suit. `prof` est le nombre de coups
 * déjà joués (ils sont dans `ligne`). La position (`joueur`, `pions`) ne sert
 * qu'à vérifier le fichier : chaque coup doit être possible, et gagnant si
 * et seulement si le fichier le dit ; aucune partie ne dépasse le nombre de
 * coups annoncé par l'en-tête (rangé dans max_coups).
 */
static uint64_t developper(uint64_t pos, uint64_t limite, int prof,
                           uint64_t joueur, uint64_t pions)
{
    const uint64_t jouables = (pions + BAS) & GRILLE;
    const uint64_t gagnantes = cases_gagnantes(joueur) & jouables;
    const uint64_t entree = pos;
    unsigned derniere = 0;              /* dernière colonne lue ici */

    while (pos < limite) {
        const uint64_t ici = pos;
        const unsigned q = quartet_lu(pos++);

        if (q == 0) {                           /* fin des suites */
            suites_closes = true;
            return pos;
        }
        if (q == 8) {                           /* renvoi */
            uint64_t d = 0;
            unsigned v;
            int decalage = 0;

            do {
                if (pos == limite) {            /* fichier coupé ici */
                    suites_closes = false;
                    return pos;
                }
                if (decalage > 60)
                    altere();
                v = quartet_lu(pos++);
                d |= (uint64_t)(v & 7) << decalage;
                decalage += 3;
            } while (v & 8);
            /*
             * Un renvoi vient juste après une descente, et vise plus haut
             * dans le fichier un coup dont les suites se terminent avant
             * lui : la lecture ne peut donc ni boucler ni s'emballer.
             */
            if (ici != entree || prof == 0 || d == 0 || d > ici ||
                (quartet_lu(ici - d) & 7) == 0)
                altere();
            developper(ici - d, ici, prof, joueur, pions);
            if (!suites_closes)
                altere();
            return pos;
        } else {                                /* un coup, gagnant ou non */
            const uint64_t bit = jouables & COLONNE((int)(q & 7) - 1);

            /* colonnes croissantes, coup possible, gagnant comme annoncé,
               et encore un coup permis après une descente */
            if ((q & 7) <= derniere || bit == 0 ||
                prof + (q < 8) >= max_coups ||
                ((bit & gagnantes) != 0) != (q > 8))
                altere();
            derniere = q & 7;
            ligne[2 + prof] = (char)('0' + derniere);
            if (q > 8) {
                const size_t n = (size_t)prof + 4;

                ligne[0] = prof % 2 ? 'B' : 'A';
                ligne[3 + prof] = '\n';
                if (fwrite(ligne, 1, n, stdout) != n)
                    erreur_fatale("sortie standard");
                nb_lues++;
            } else {
                pos = developper(pos, limite, prof + 1,
                                 pions ^ joueur, pions | bit);
                if (!suites_closes)
                    return pos;                 /* fichier coupé plus bas */
            }
        }
    }
    suites_closes = false;
    return pos;
}

/* Mode -d, format compact ; `deja` : les n premiers octets, déjà lus. */
static int decoder_compact(FILE *f, const unsigned char *deja, size_t n)
{
    size_t capacite = (size_t)1 << 20, lus;
    unsigned char *octets = malloc(capacite);
    uint64_t total = 0, fin = 0, calculee = UINT64_C(0xCBF29CE484222325);
    uint64_t nb_flux, pos;
    bool intact;

    if (octets != NULL)
        memcpy(octets, deja, n);
    while (octets != NULL &&
           (lus = fread(octets + n, 1, capacite - n, f)) != 0) {
        n += lus;
        if (n == capacite) {                    /* plein : on double */
            unsigned char *plus = capacite > SIZE_MAX / 2
                                ? NULL : realloc(octets, capacite *= 2);

            if (plus == NULL)
                free(octets);
            octets = plus;
        }
    }
    if (octets == NULL) {
        fprintf(stderr, "%s : memoire insuffisante pour le relire\n", FICHIER);
        fclose(f);
        return EXIT_FAILURE;
    }
    if (ferror(f)) {
        perror(FICHIER);
        fclose(f);
        free(octets);
        return EXIT_FAILURE;
    }
    fclose(f);
    if (n < TAILLE_ENTETE) {
        fprintf(stderr, "%s : fichier incomplet (calcul interrompu ?), "
                "0 parties lues\n", FICHIER);
        free(octets);
        return EXIT_FAILURE;
    }
    /* "#P4z1 NN\n" : NN borne la longueur des parties */
    max_coups = 10 * (octets[6] - '0') + (octets[7] - '0');
    if (octets[6] < '0' || octets[6] > '9' || octets[7] < '0' ||
        octets[7] > '9' || max_coups < 1 || max_coups > CASES ||
        octets[TAILLE_ENTETE - 1] != '\n')
        altere();

    /* la fin du fichier est-elle là, et la somme de contrôle juste ? */
    intact = n > TAILLE_ENTETE + TAILLE_FIN;
    if (intact) {
        for (size_t i = 0; i < n - 8; i++)
            calculee = (calculee ^ octets[i]) * UINT64_C(0x100000001B3);
        for (size_t i = n - 16; i < n - 8; i++)
            total = total << 8 | octets[i];
        for (size_t i = n - 8; i < n; i++)
            fin = fin << 8 | octets[i];
        intact = (fin == calculee);
    }
    flux = octets + TAILLE_ENTETE;
    nb_flux = 2 * (uint64_t)(n - TAILLE_ENTETE - (intact ? TAILLE_FIN : 0));
    pos = developper(0, nb_flux, 0, 0, 0);
    fflush(stdout);                     /* la liste, puis les messages */
    free(octets);

    if (!intact) {
        /* le parcours est-il allé au bout, avec une fin de fichier fausse ? */
        const bool faux = suites_closes &&
                          n - TAILLE_ENTETE - (pos + 1) / 2 >= TAILLE_FIN;

        fprintf(stderr, "%s : fichier %s, %" PRIu64 " parties lues\n", FICHIER,
                faux ? "altere (somme de controle fausse)"
                     : "incomplet (calcul interrompu ?)", nb_lues);
        return EXIT_FAILURE;
    }
    if (!suites_closes || (pos + 1) / 2 != nb_flux / 2 || nb_lues != total)
        altere();
    return EXIT_SUCCESS;
}

/* Mode -d : affiche chaque partie sous la forme "A 4455667". */
static int decoder(void)
{
    unsigned char e[TAILLE_ENREG];
    uint64_t invalides = 0;
    size_t lus;
    FILE *f = fopen(FICHIER, "rb");

    if (f == NULL) {
        perror(FICHIER);
        return EXIT_FAILURE;
    }
    lus = fread(e, 1, sizeof e, f);
    if (lus >= 4 && memcmp(e, ENTETE, 4) == 0) {        /* "#P4z" : compact */
        if (lus >= strlen(ENTETE) && memcmp(e, ENTETE, strlen(ENTETE)) != 0) {
            fprintf(stderr, "%s : version du format compact inconnue\n",
                    FICHIER);
            fclose(f);
            return EXIT_FAILURE;
        }
        return decoder_compact(f, e, lus);
    }
    for (; lus == sizeof e; lus = fread(e, 1, sizeof e, f)) {
        char coups[CASES + 1];
        unsigned v;
        int n = 0;
        bool valide = true;

        while (n < CASES && (v = coup_enregistre(e, n)) != 0)
            coups[n++] = (char)('0' + v);
        coups[n] = '\0';
        for (int i = n; i < CASES; i++)         /* plus rien après la fin */
            if (coup_enregistre(e, i) != 0)
                valide = false;
        /* A joue le 1er coup, le 3e, le 5e... : il gagne en un nombre impair */
        if ((e[0] >> 6) != (n % 2 ? 1 : 2) || !partie_possible(coups, n))
            valide = false;

        if (valide) {
            printf("%c %s\n", n % 2 ? 'A' : 'B', coups);
        } else {
            invalides++;
            printf("? ");
            for (int i = 0; i < TAILLE_ENREG; i++)
                printf("%02x", (unsigned)e[i]);
            printf("\n");
        }
    }
    if (ferror(f)) {
        perror(FICHIER);
        fclose(f);
        return EXIT_FAILURE;
    }
    fclose(f);
    fflush(stdout);                     /* la liste, puis les messages */
    if (lus != 0)
        fprintf(stderr, "%s : %d octets en trop en fin de fichier "
                "(dernier enregistrement incomplet)\n", FICHIER, (int)lus);
    if (invalides != 0)
        fprintf(stderr, "%s : %" PRIu64 " enregistrement(s) invalide(s)\n",
                FICHIER, invalides);
    return (lus != 0 || invalides != 0) ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void usage(FILE *sortie, const char *programme)
{
    fprintf(sortie,
        "usage : %s -c|-s|-d|-h [-n N] [-q] [-z]\n"
        "  -c    calcule les parties gagnees : les enregistre dans %s\n"
        "        et les affiche en binaire\n"
        "  -s    compte les parties gagnees sans rien enregistrer\n"
        "  -d    relit %s et affiche chaque partie (gagnant puis coups)\n"
        "  -n N  avec -c ou -s : parties d'au plus N coups (entre 1 et %d)\n"
        "  -q    avec -c : n'affiche pas les parties en binaire\n"
        "  -z    avec -c : fichier au format compact, sans affichage\n"
        "  -h    affiche cette aide\n"
        "Sans -n, l'exploration ne se termine pas : -c remplit le disque.\n",
        programme, FICHIER, FICHIER, CASES);
}

typedef enum { AUCUN, AIDE, CALCUL, SIMULATION, LECTURE } Mode;

int main(int argc, char *argv[])
{
    Mode mode = AUCUN;
    const char *programme = (argc > 0 && argv[0][0] != '\0') ? argv[0]
                                                              : "puissance4";
    int statut = EXIT_SUCCESS;

    for (int i = 1; i < argc && mode != AIDE; i++) {
        const char *a = argv[i];

        if (strcmp(a, "-h") == 0) {
            mode = AIDE;
        } else if (strcmp(a, "-c") == 0 || strcmp(a, "-s") == 0 ||
                   strcmp(a, "-d") == 0) {
            const Mode demande = a[1] == 'c' ? CALCUL
                               : a[1] == 's' ? SIMULATION : LECTURE;

            if (mode != AUCUN && mode != demande) {
                fprintf(stderr, "%s : -c, -s et -d s'excluent\n", programme);
                return EXIT_FAILURE;
            }
            mode = demande;
        } else if (strcmp(a, "-q") == 0) {
            affichage = false;
        } else if (strcmp(a, "-z") == 0) {
            compact = true;
            affichage = false;
        } else if (strcmp(a, "-n") == 0) {
            char *fin = NULL;
            const long n = (++i < argc) ? strtol(argv[i], &fin, 10) : 0;

            if (fin == NULL || fin == argv[i] || *fin != '\0' ||
                n < 1 || n > CASES) {
                fprintf(stderr, "%s : -n attend un entier entre 1 et %d\n",
                        programme, CASES);
                return EXIT_FAILURE;
            }
            max_coups = (int)n;
        } else {
            fprintf(stderr, "%s : option invalide : %s\n", programme, a);
            usage(stderr, programme);
            return EXIT_FAILURE;
        }
    }

    initialiser_tables();
    switch (mode) {
    case AIDE:
        usage(stdout, programme);
        break;
    case CALCUL:
        statut = calculer();
        break;
    case SIMULATION:
        statut = simuler();
        break;
    case LECTURE:
        statut = decoder();
        break;
    default:
        usage(stderr, programme);
        return EXIT_FAILURE;
    }
    /* une écriture perdue sur la sortie standard est aussi un échec */
    if (fflush(stdout) != 0 || ferror(stdout)) {
        perror("sortie standard");
        statut = EXIT_FAILURE;
    }
    return statut;
}
