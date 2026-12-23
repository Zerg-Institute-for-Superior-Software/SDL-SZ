/* A stand-in for the header of libsndio, with the parts that SDL uses */
#ifndef fake_sndio_h_
#define fake_sndio_h_

#include <poll.h>
#include <stddef.h>

#define SIO_DEVANY "default"
#define SIO_PLAY   1
#define SIO_REC    2

#define SIO_BPS(bits) (((bits) <= 8) ? 1 : (((bits) <= 16) ? 2 : 4))

struct sio_hdl;

struct sio_par
{
    unsigned int bits;
    unsigned int bps;
    unsigned int sig;
    unsigned int le;
    unsigned int msb;
    unsigned int rchan; /* For recording */
    unsigned int pchan; /* For playback */
    unsigned int rate;
    unsigned int bufsz;
    unsigned int xrun;
    unsigned int round;
    unsigned int appbufsz;
};

extern struct sio_hdl *sio_open(const char *name, unsigned int mode, int nbio);
extern void sio_close(struct sio_hdl *hdl);
extern int sio_setpar(struct sio_hdl *hdl, struct sio_par *par);
extern int sio_getpar(struct sio_hdl *hdl, struct sio_par *par);
extern int sio_start(struct sio_hdl *hdl);
extern int sio_stop(struct sio_hdl *hdl);
extern size_t sio_read(struct sio_hdl *hdl, void *addr, size_t nbytes);
extern size_t sio_write(struct sio_hdl *hdl, const void *addr, size_t nbytes);
extern int sio_nfds(struct sio_hdl *hdl);
extern int sio_pollfd(struct sio_hdl *hdl, struct pollfd *pfd, int events);
extern int sio_revents(struct sio_hdl *hdl, struct pollfd *pfd);
extern int sio_eof(struct sio_hdl *hdl);
extern void sio_initpar(struct sio_par *par);

#endif /* fake_sndio_h_ */
