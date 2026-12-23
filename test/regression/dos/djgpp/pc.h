/* The parts of DJGPP's <pc.h> that SDL uses */
#ifndef fake_pc_h_
#define fake_pc_h_

unsigned char inportb(unsigned short port);
void outportb(unsigned short port, unsigned char data);

#endif /* fake_pc_h_ */
