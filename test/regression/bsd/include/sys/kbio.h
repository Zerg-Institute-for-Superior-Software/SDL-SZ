/* A stand-in for the header of FreeBSD, with the parts that SDL uses */
#ifndef fake_kbio_h_
#define fake_kbio_h_

#include <sys/ioctl.h>
#include <sys/types.h>

#define KDGKBMODE  _IOR('K', 6, int)
#define KDSKBMODE  _IO('K', 7)
#define K_RAW      0
#define K_XLATE    1
#define K_CODE     2
#define KDGKBSTATE _IOR('K', 19, int)
#define KDSKBSTATE _IO('K', 20)
#define CLKED      1
#define NLKED      2
#define SLKED      4
#define ALKED      8
#define LED_CAP    1
#define LED_NUM    2
#define LED_SCR    4

struct keyboard_info
{
    int kb_index;
    char kb_name[16];
    int kb_unit;
    int kb_type;
    int kb_config;
    int kb_flags;
};
typedef struct keyboard_info keyboard_info_t;

#define KDGKBINFO _IOR('K', 101, keyboard_info_t)

#define NUM_KEYS     256 /* The second half is for the same keys together with AltGr */
#define NUM_STATES   8
#define ALTGR_OFFSET 128

struct keyent_t
{
    u_int map[NUM_STATES];
    u_char spcl;
    u_char flgs;
};
#define FLAG_LOCK_O 0
#define FLAG_LOCK_C 1
#define FLAG_LOCK_N 2

struct keymap
{
    u_short n_keys;
    struct keyent_t key[NUM_KEYS];
    struct keyent_t behind_the_end[ALTGR_OFFSET]; /* Not in the real one, this is for the test */
};
typedef struct keymap keymap_t;

#define GIO_KEYMAP _IOR('k', 6, keymap_t)

#define NUM_DEADKEYS    15
#define NUM_ACCENTCHARS 52

struct acc_t
{
    u_int accchar;
    u_int map[NUM_ACCENTCHARS][2];
};

struct accentmap
{
    u_short n_accs;
    struct acc_t acc[NUM_DEADKEYS];
};
typedef struct accentmap accentmap_t;

#define GIO_DEADKEYMAP _IOR('k', 8, accentmap_t)

/* Special keys */
#define SPCLKEY 0x80000000
enum
{
    NOP, LSH = 0x02, RSH, CLK, NLK, SLK, LALT, BTAB, LCTR, NEXT, F_SCR, L_SCR = 0x1a, F_FN, L_FN = 0x7a,
    RCTR = 0x80, RALT, ALK, ASH, META, RBT, DBG, SUSP, SPSC,
    DGRA, DACU, DCIR, DTIL, DMAC, DBRE, DDOT, DUML, DSLA, DRIN, DCED, DAPO, DDAC, DOGO, DCAR,
    STBY, PREV, PNC, LSHA, RSHA, LCTRA, RCTRA, LALTA, RALTA, HALT, PDWN, PASTE
};
#define F_ACC DGRA
#define L_ACC DCAR
#define F(x)  ((x) + F_FN - 1)
#define S(x)  ((x) + F_SCR - 1)

#endif /* fake_kbio_h_ */
