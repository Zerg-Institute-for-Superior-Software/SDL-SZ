/* A stand-in for the header of OpenBSD, with the parts that SDL uses */
#ifndef fake_wsksymvar_h_
#define fake_wsksymvar_h_

#include <dev/wscons/wsksymdef.h>

struct wscons_keymap
{
    keysym_t command;
    keysym_t group1[2];
    keysym_t group2[2];
};

#endif /* fake_wsksymvar_h_ */
