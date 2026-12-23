/* A stand-in for the header of OpenBSD, with the parts that SDL uses. Not all of the values are the real ones. */
#ifndef fake_wsksymdef_h_
#define fake_wsksymdef_h_

#include <sys/types.h>

typedef u_int16_t keysym_t;
typedef u_int32_t kbd_t;

enum
{
    /* These are Latin-1 characters */
    KS_BackSpace = 0x08, KS_Tab, KS_Linefeed, KS_Return = 0x0d, KS_Escape = 0x1b, KS_Delete = 0x7f,
    KS_space = 0x20, KS_exclam, KS_quotedbl, KS_numbersign, KS_apostrophe = 0x27, KS_parenleft, KS_parenright,
    KS_asterisk, KS_plus, KS_comma, KS_minus, KS_period, KS_slash,
    KS_0, KS_1, KS_2, KS_3, KS_4, KS_5, KS_6, KS_7, KS_8, KS_9,
    KS_semicolon = 0x3b, KS_less, KS_equal, KS_greater, KS_question, KS_at,
    KS_A, KS_C = 'C', KS_E = 'E', KS_I = 'I', KS_N = 'N', KS_O = 'O', KS_S = 'S', KS_U = 'U', KS_Y = 'Y', KS_Z,
    KS_bracketleft, KS_backslash, KS_bracketright, KS_asciicircum, KS_grave = 0x60,
    KS_a, KS_b, KS_c, KS_d, KS_e, KS_f, KS_g, KS_h, KS_i, KS_j, KS_k, KS_l, KS_m,
    KS_n, KS_o, KS_p, KS_q, KS_r, KS_s, KS_t, KS_u, KS_v, KS_w, KS_x, KS_y, KS_z,
    KS_braceleft, KS_bar, KS_braceright, KS_asciitilde,
    KS_exclamdown = 0xa1, KS_cent, KS_sterling, KS_currency, KS_yen, KS_section = 0xa7, KS_copyright = 0xa9,
    KS_guillemotleft = 0xab, KS_acute = 0xb4, KS_cedilla = 0xb8, KS_guillemotright = 0xbb, KS_questiondown = 0xbf,
    KS_Agrave, KS_Aacute, KS_Acircumflex, KS_Atilde, KS_Adiaeresis, KS_Aring, KS_Ccedilla = 0xc7,
    KS_Egrave, KS_Eacute, KS_Ecircumflex, KS_Ediaeresis, KS_Igrave, KS_Iacute, KS_Icircumflex, KS_Idiaeresis,
    KS_Ntilde = 0xd1, KS_Ograve, KS_Oacute, KS_Ocircumflex, KS_Otilde, KS_Odiaeresis,
    KS_Ugrave = 0xd9, KS_Uacute, KS_Ucircumflex, KS_Udiaeresis, KS_Yacute,
    KS_agrave = 0xe0, KS_aacute, KS_acircumflex, KS_atilde, KS_adiaeresis, KS_aring, KS_ccedilla = 0xe7,
    KS_egrave, KS_eacute, KS_ecircumflex, KS_ediaeresis, KS_igrave, KS_iacute, KS_icircumflex, KS_idiaeresis,
    KS_ntilde = 0xf1, KS_ograve, KS_oacute, KS_ocircumflex, KS_otilde, KS_odiaeresis,
    KS_ugrave = 0xf9, KS_uacute, KS_ucircumflex, KS_udiaeresis, KS_yacute, KS_ydiaeresis = 0xff,

    KS_L2_Scaron = 0x1a9, KS_L2_Zcaron = 0x1ae, KS_L2_caron = 0x1b7, KS_L2_scaron = 0x1b9, KS_L2_zcaron = 0x1be,

    KS_Shift_L = 0xf101, KS_Shift_R, KS_Control_L, KS_Control_R, KS_Caps_Lock, KS_Shift_Lock, KS_Alt_L, KS_Alt_R,
    KS_Multi_key, KS_Mode_switch, KS_Num_Lock, KS_Hold_Screen, KS_Meta_L = 0xf110, KS_Meta_R,
    KS_Zenkaku_Hankaku, KS_Hiragana_Katakana, KS_Henkan = 0xf115, KS_Muhenkan, KS_Mode_Lock,

    KS_KP_Up = 0xf201, KS_KP_Down, KS_KP_Left, KS_KP_Right, KS_KP_Prior, KS_KP_Insert, KS_KP_Delete,
    KS_KP_Tab, KS_KP_Enter = 0xf20d, KS_KP_Multiply = 0xf22a, KS_KP_Add, KS_KP_Subtract = 0xf22d, KS_KP_Divide = 0xf22f,
    KS_KP_0, KS_KP_1, KS_KP_2, KS_KP_3, KS_KP_4, KS_KP_5, KS_KP_6, KS_KP_7, KS_KP_8, KS_KP_9, KS_KP_Equal = 0xf23d,

    KS_f1 = 0xf300, KS_f2, KS_f3, KS_f4, KS_f5, KS_f6, KS_f7, KS_f8, KS_f9, KS_f10, KS_f11, KS_f12,
    KS_f13, KS_f14, KS_f15, KS_f16, KS_f17, KS_f18, KS_f19, KS_f20, KS_f21, KS_f22, KS_f23, KS_f24,
    KS_F1 = 0xf340, KS_Home = 0xf381, KS_Up, KS_Down, KS_Left, KS_Right, KS_End, KS_Insert, KS_Pause, KS_Print_Screen, KS_Menu,

    KS_Cmd_ScrollBack = 0xf420, KS_Cmd_ScrollFwd,

    KS_voidSymbol = 0xf500,

    KS_dead_grave = 0xf801, KS_dead_acute, KS_dead_circumflex, KS_dead_tilde, KS_dead_diaeresis,
    KS_dead_abovering, KS_dead_cedilla, KS_dead_caron
};

#define KS_GROUP_Mod      0xf100
#define KS_GROUP_Keypad   0xf200
#define KS_GROUP_Function 0xf300
#define KS_GROUP_Command  0xf400
#define KS_GROUP_Internal 0xf500
#define KS_GROUP_Dead     0xf800
#define KS_GROUP_Ascii    0xf801 /* Not encoded in the symbol */

#define KS_GROUP(v) ((((v) & 0xf000) == 0xf000) ? ((v) & 0xff00) : KS_GROUP_Ascii)

#define KS_NUMKEYCODES 4096

#define KB_METAESC 0x0200

#endif /* fake_wsksymdef_h_ */
