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
 *   -h     aide
 *
 * Les parties nulles (grille pleine sans alignement) ne sont ni écrites ni
 * comptées.
 *
 * Format de test.cod : une suite d'enregistrements de 16 octets (128 bits,
 * poids fort en tête) :
 *      2 bits      gagnant : 01 = A, 10 = B
 *     42 x 3 bits  colonne (1 à 7) de chaque coup, dans l'ordre ; 0 = fin
 *
 * ATTENTION : sans -n, l'exploration complète est hors de portée (le nombre
 * de parties est astronomique). Le mode -c écrit alors jusqu'à plusieurs
 * centaines de Mo par seconde et ne s'arrête que lorsque le disque est plein.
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

static int max_coups = CASES;           /* option -n */
static bool affichage = true;           /* option -q */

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

    explorer(0, 0, 0, 0, 0);

    vider();
    if (fclose(fichier) != 0)
        erreur_fatale(FICHIER);
    if (fflush(stdout) != 0)            /* l'affichage, puis le bilan */
        erreur_fatale("sortie standard");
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
    while ((lus = fread(e, 1, sizeof e, f)) == sizeof e) {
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
        "usage : %s -c|-s|-d|-h [-n N] [-q]\n"
        "  -c    calcule les parties gagnees : les enregistre dans %s\n"
        "        et les affiche en binaire\n"
        "  -s    compte les parties gagnees sans rien enregistrer\n"
        "  -d    relit %s et affiche chaque partie (gagnant puis coups)\n"
        "  -n N  avec -c ou -s : parties d'au plus N coups (entre 1 et %d)\n"
        "  -q    avec -c : n'affiche pas les parties en binaire\n"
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
