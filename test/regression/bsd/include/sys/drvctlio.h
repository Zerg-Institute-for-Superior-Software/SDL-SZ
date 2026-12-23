/* A stand-in for the header of NetBSD, with the parts that SDL uses */
#ifndef fake_drvctlio_h_
#define fake_drvctlio_h_

#include <stddef.h>
#include <sys/ioctl.h>

#define DRVCTLDEV "/dev/drvctl"

struct devlistargs
{
    char l_devname[16];
    char (*l_childname)[16];
    size_t l_children;
};

#define DRVLISTDEV _IOWR('D', 126, struct devlistargs)

#endif /* fake_drvctlio_h_ */
