/* The parts of DJGPP's <dpmi.h> that SDL uses */
#ifndef fake_dpmi_h_
#define fake_dpmi_h_

typedef union
{
    struct
    {
        unsigned short di, di_hi;
        unsigned short si, si_hi;
        unsigned short bp, bp_hi;
        unsigned short res, res_hi;
        unsigned short bx, bx_hi;
        unsigned short dx, dx_hi;
        unsigned short cx, cx_hi;
        unsigned short ax, ax_hi;
        unsigned short flags, es, ds, fs, gs, ip, cs, sp, ss;
    } x;
    struct
    {
        unsigned char edi[4];
        unsigned char esi[4];
        unsigned char ebp[4];
        unsigned char res[4];
        unsigned char bl, bh, ebx_b2, ebx_b3;
        unsigned char dl, dh, edx_b2, edx_b3;
        unsigned char cl, ch, ecx_b2, ecx_b3;
        unsigned char al, ah, eax_b2, eax_b3;
    } h;
} __dpmi_regs;

typedef struct
{
    unsigned long handle;
    unsigned long size;
    unsigned long address;
} __dpmi_meminfo;

typedef struct
{
    unsigned long size;
    unsigned long pm_offset;
    unsigned short pm_selector;
    unsigned short rm_offset;
    unsigned short rm_segment;
} _go32_dpmi_seginfo;

int __dpmi_int(int vector, __dpmi_regs *regs);
int __dpmi_simulate_real_mode_procedure_retf(__dpmi_regs *regs);
int __dpmi_physical_address_mapping(__dpmi_meminfo *info);
int __dpmi_free_physical_address_mapping(__dpmi_meminfo *info);

int _go32_dpmi_lock_code(void *address, unsigned long size);
int _go32_dpmi_lock_data(void *address, unsigned long size);
int _go32_dpmi_allocate_dos_memory(_go32_dpmi_seginfo *info);
int _go32_dpmi_free_dos_memory(_go32_dpmi_seginfo *info);
int _go32_dpmi_get_protected_mode_interrupt_vector(int vector, _go32_dpmi_seginfo *info);
int _go32_dpmi_set_protected_mode_interrupt_vector(int vector, _go32_dpmi_seginfo *info);
int _go32_dpmi_chain_protected_mode_interrupt_vector(int vector, _go32_dpmi_seginfo *info);

#endif /* fake_dpmi_h_ */
