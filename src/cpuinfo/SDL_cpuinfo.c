/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#include "SDL_internal.h"

#include "SDL_cpuinfo_c.h"
#include "../stdlib/SDL_simd_dispatch_c.h"

#if defined(SDL_PLATFORM_WINDOWS)
#include "../core/windows/SDL_windows.h"

#ifndef ALL_PROCESSOR_GROUPS
#define ALL_PROCESSOR_GROUPS    0xFFFF
#endif
#endif // SDL_PLATFORM_WINDOWS

// CPU feature detection for SDL

#if defined(HAVE_GETPAGESIZE) && !defined(SDL_PLATFORM_WINDOWS)
#define USE_GETPAGESIZE
#endif

#if defined(HAVE_SYSCONF) || defined(USE_GETPAGESIZE)
#include <unistd.h>
#endif
#ifdef HAVE_SYSCTLBYNAME
#include <sys/types.h>
#include <sys/sysctl.h>
#endif
#if defined(SDL_PLATFORM_MACOS) && (defined(__ppc__) || defined(__ppc64__))
#include <sys/sysctl.h> // For AltiVec check
#elif defined(SDL_PLATFORM_OPENBSD) && defined(__powerpc__) && !defined(HAVE_ELF_AUX_INFO)
#include <sys/types.h>
#include <sys/sysctl.h> // For AltiVec check
#include <machine/cpu.h>
#elif defined(SDL_PLATFORM_FREEBSD) && defined(__powerpc__) && defined(HAVE_ELF_AUX_INFO)
#include <machine/cpu.h>
#elif defined(SDL_ALTIVEC_BLITTERS) && defined(HAVE_SETJMP)
#include <signal.h>
#include <setjmp.h>
#endif

#if (defined(SDL_PLATFORM_LINUX) || defined(SDL_PLATFORM_ANDROID)) && defined(__arm__)
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <elf.h>

// #include <asm/hwcap.h>
#ifndef AT_HWCAP
#define AT_HWCAP 16
#endif
#ifndef AT_PLATFORM
#define AT_PLATFORM 15
#endif
#ifndef HWCAP_NEON
#define HWCAP_NEON (1 << 12)
#endif
#endif

#if defined (SDL_PLATFORM_FREEBSD)
#include <sys/param.h>
#endif

#if defined(HAVE_GETAUXVAL) || defined(HAVE_ELF_AUX_INFO) || defined(SDL_PLATFORM_ANDROID)
#include <sys/auxv.h>
#endif

#ifndef PPC_FEATURE_HAS_ALTIVEC
#define PPC_FEATURE_HAS_ALTIVEC 0x10000000
#endif

#ifdef SDL_PLATFORM_RISCOS
#include <kernel.h>
#include <swis.h>
#endif
#ifdef SDL_PLATFORM_3DS
#include <3ds.h>
#endif
#ifdef SDL_PLATFORM_PS2
#include <kernel.h>
#endif

#ifdef SDL_PLATFORM_HAIKU
#include <kernel/OS.h>
#endif

#define CPU_HAS_ALTIVEC  (1 << 0)
#define CPU_HAS_MMX      (1 << 1)
#define CPU_HAS_SSE      (1 << 2)
#define CPU_HAS_SSE2     (1 << 3)
#define CPU_HAS_SSE3     (1 << 4)
#define CPU_HAS_SSE41    (1 << 5)
#define CPU_HAS_SSE42    (1 << 6)
#define CPU_HAS_AVX      (1 << 7)
#define CPU_HAS_AVX2     (1 << 8)
#define CPU_HAS_NEON     (1 << 9)
#define CPU_HAS_AVX512F  (1 << 10)
#define CPU_HAS_ARM_SIMD (1 << 11)
#define CPU_HAS_LSX        (1u << 12)
#define CPU_HAS_LASX       (1u << 13)
#define CPU_HAS_SVE2       (1u << 14)
#define CPU_HAS_AVX512BW   (1u << 15)
#define CPU_HAS_AVX512VL   (1u << 16)
#define CPU_HAS_AVX512VBMI (1u << 17)
#define CPU_HAS_AVX10      (1u << 18)
#define CPU_HAS_ARM_SME    (1u << 19)
#define CPU_HAS_RISCV_RVV  (1u << 20)
#define CPU_HAS_FMA3       (1u << 21)
#define CPU_HAS_PCLMULQDQ  (1u << 22)
#define CPU_HAS_VPCLMULQDQ (1u << 23)

#define CPU_CFG2      0x2
#define CPU_CFG2_LSX  (1 << 6)
#define CPU_CFG2_LASX (1 << 7)

#if !defined(SDL_CPUINFO_DISABLED) && \
    !((defined(SDL_PLATFORM_MACOS) && (defined(__ppc__) || defined(__ppc64__))) || (defined(SDL_PLATFORM_OPENBSD) && defined(__powerpc__))) && \
    !(defined(SDL_PLATFORM_FREEBSD) && defined(__powerpc__)) && \
    !(defined(SDL_PLATFORM_LINUX) && defined(__powerpc__) && defined(HAVE_GETAUXVAL)) && \
    defined(SDL_ALTIVEC_BLITTERS) && defined(HAVE_SETJMP)
/* This is the brute force way of detecting instruction sets...
   the idea is borrowed from the libmpeg2 library - thanks!
 */
static jmp_buf jmpbuf;
static void illegal_instruction(int sig)
{
    longjmp(jmpbuf, 1);
}
#endif // HAVE_SETJMP

static int CPU_haveCPUID(void)
{
    int has_CPUID = 0;

/* *INDENT-OFF* */ // clang-format off
#ifndef SDL_PLATFORM_EMSCRIPTEN
#if (defined(__GNUC__) || defined(__llvm__)) && defined(__i386__)
    __asm__ (
"        pushfl                      # Get original EFLAGS             \n"
"        popl    %%eax                                                 \n"
"        movl    %%eax,%%ecx                                           \n"
"        xorl    $0x200000,%%eax     # Flip ID bit in EFLAGS           \n"
"        pushl   %%eax               # Save new EFLAGS value on stack  \n"
"        popfl                       # Replace current EFLAGS value    \n"
"        pushfl                      # Get new EFLAGS                  \n"
"        popl    %%eax               # Store new EFLAGS in EAX         \n"
"        xorl    %%ecx,%%eax         # Can not toggle ID bit,          \n"
"        jz      1f                  # Processor=80486                 \n"
"        movl    $1,%0               # We have CPUID support           \n"
"1:                                                                    \n"
    : "+r" (has_CPUID)
    :
    : "%eax", "%ecx", "cc"
    );
#elif (defined(__GNUC__) || defined(__llvm__)) && defined(__x86_64__) && !defined(__arm64ec__)
    /* Every x86-64 CPU implements CPUID by architectural definition.
       Avoid pushfq/popq inline asm, which clobbers the System V AMD64 red zone. */
    has_CPUID = 1;
#elif defined(_MSC_VER) && defined(_M_IX86)
    __asm {
        pushfd                      ; Get original EFLAGS
        pop     eax
        mov     ecx, eax
        xor     eax, 200000h        ; Flip ID bit in EFLAGS
        push    eax                 ; Save new EFLAGS value on stack
        popfd                       ; Replace current EFLAGS value
        pushfd                      ; Get new EFLAGS
        pop     eax                 ; Store new EFLAGS in EAX
        xor     eax, ecx            ; Can not toggle ID bit,
        jz      done                ; Processor=80486
        mov     has_CPUID,1         ; We have CPUID support
done:
    }
#elif defined(_MSC_VER) && defined(_M_X64)
    has_CPUID = 1;
#elif defined(__sun) && defined(__i386)
    __asm (
"       pushfl                 \n"
"       popl    %eax           \n"
"       movl    %eax,%ecx      \n"
"       xorl    $0x200000,%eax \n"
"       pushl   %eax           \n"
"       popfl                  \n"
"       pushfl                 \n"
"       popl    %eax           \n"
"       xorl    %ecx,%eax      \n"
"       jz      1f             \n"
"       movl    $1,-8(%ebp)    \n"
"1:                            \n"
    );
#elif defined(__sun) && defined(__amd64)
    has_CPUID = 1;
#endif
#endif // !SDL_PLATFORM_EMSCRIPTEN
/* *INDENT-ON* */ // clang-format on
    return has_CPUID;
}

#if (defined(__GNUC__) || defined(__llvm__)) && defined(__i386__)
#define cpuid_ex(func, subfunc, a, b, c, d)   \
    __asm__ __volatile__(                     \
        "        movl %%ebx, %%esi  \n"       \
        "        cpuid              \n"       \
        "        xchgl %%ebx, %%esi \n"       \
        : "=a"(a), "=&S"(b), "=c"(c), "=d"(d) \
        : "a"(func), "c"(subfunc)             \
        : "cc")
#elif (defined(__GNUC__) || defined(__llvm__)) && defined(__x86_64__) && !defined(__arm64ec__)
#define cpuid_ex(func, subfunc, a, b, c, d)   \
    __asm__ __volatile__(                     \
        "        movq %%rbx, %%rsi  \n"       \
        "        cpuid              \n"       \
        "        xchgq %%rbx, %%rsi \n"       \
        : "=a"(a), "=&S"(b), "=c"(c), "=d"(d) \
        : "a"(func), "c"(subfunc)             \
        : "cc")
#elif defined(_MSC_VER) && defined(_M_IX86)
#define cpuid_ex(func, subfunc, a, b, c, d) \
    __asm { \
        __asm mov eax, func \
        __asm mov ecx, subfunc \
        __asm cpuid \
        __asm mov a, eax \
        __asm mov b, ebx \
        __asm mov c, ecx \
        __asm mov d, edx                   \
    }
#elif (defined(_MSC_VER) && defined(_M_X64))
// Use __cpuidex instead of __cpuid because ICL does not clear ecx register
#define cpuid_ex(func, subfunc, a, b, c, d)     \
    {                                           \
        int CPUInfo[4];                         \
        __cpuidex(CPUInfo, (func), (subfunc));  \
        a = CPUInfo[0];                         \
        b = CPUInfo[1];                         \
        c = CPUInfo[2];                         \
        d = CPUInfo[3];                         \
    }
#else
#define cpuid_ex(func, subfunc, a, b, c, d) \
    do {                                    \
        (void)(func);                       \
        (void)(subfunc);                    \
        a = b = c = d = 0;                  \
        (void)a;                            \
        (void)b;                            \
        (void)c;                            \
        (void)d;                            \
    } while (0)
#endif
#define cpuid(func, a, b, c, d) cpuid_ex(func, 0, a, b, c, d)

static int CPU_CPUIDFeatures[4];
static int CPU_CPUIDMaxFunction = 0;
static bool CPU_OSSavesYMM = false;
static bool CPU_OSSavesOpmask = false;
static bool CPU_OSSavesZMM = false;

static void CPU_calcCPUIDFeatures(void)
{
    static SDL_SpinLock lock = 0;
    static bool checked = false;

    SDL_LockSpinlock(&lock);
    if (!checked) {
        checked = true;
        if (CPU_haveCPUID()) {
            int a, b, c, d;
            cpuid(0, a, b, c, d);
            CPU_CPUIDMaxFunction = a;
            if (CPU_CPUIDMaxFunction >= 1) {
                cpuid(1, a, b, c, d);
                CPU_CPUIDFeatures[0] = a;
                CPU_CPUIDFeatures[1] = b;
                CPU_CPUIDFeatures[2] = c;
                CPU_CPUIDFeatures[3] = d;

                // Check to make sure we can call xgetbv
                if (c & 0x08000000) {
                    // Initialize to 0 so unsupported compiler fallbacks never read stale CPUID leaf 1 EAX
                    a = 0;
                    // Call xgetbv to see if YMM (etc) register state is saved
#if (defined(__GNUC__) || defined(__llvm__)) && (defined(__i386__) || defined(__x86_64__)) && !defined(__arm64ec__)
                    __asm__(".byte 0x0f, 0x01, 0xd0"
                            : "=a"(a)
                            : "c"(0)
                            : "%edx");
#elif defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64)) && (_MSC_FULL_VER >= 160040219) // VS2010 SP1
                    a = (int)_xgetbv(0);
#elif defined(_MSC_VER) && defined(_M_IX86)
                    __asm
                        {
                        xor ecx, ecx
                        _asm _emit 0x0f _asm _emit 0x01 _asm _emit 0xd0
                        mov a, eax
                        }
#endif
                    CPU_OSSavesYMM = ((a & 6) == 6) ? true : false;
                    CPU_OSSavesOpmask = (CPU_OSSavesYMM && ((a & 0x20) == 0x20)) ? true : false;
                    CPU_OSSavesZMM = (CPU_OSSavesYMM && ((a & 0xe0) == 0xe0)) ? true : false;
                }
            }
        }
    }
    SDL_UnlockSpinlock(&lock);
}

static int CPU_haveAltiVec(void)
{
    volatile int altivec = 0;
#ifndef SDL_CPUINFO_DISABLED
#if (defined(SDL_PLATFORM_FREEBSD) || defined(SDL_PLATFORM_OPENBSD)) && defined(__powerpc__) && defined(HAVE_ELF_AUX_INFO)
    unsigned long cpufeatures;
    if (elf_aux_info(AT_HWCAP, &cpufeatures, sizeof(cpufeatures)) != 0) {
        cpufeatures = 0;
    }
    altivec = cpufeatures & PPC_FEATURE_HAS_ALTIVEC;
#elif (defined(SDL_PLATFORM_MACOS) && (defined(__ppc__) || defined(__ppc64__))) || (defined(SDL_PLATFORM_OPENBSD) && defined(__powerpc__))
#ifdef SDL_PLATFORM_OPENBSD
    int selectors[2] = { CTL_MACHDEP, CPU_ALTIVEC };
#else
    int selectors[2] = { CTL_HW, HW_VECTORUNIT };
#endif
    int hasVectorUnit = 0;
    size_t length = sizeof(hasVectorUnit);
    int error = sysctl(selectors, 2, &hasVectorUnit, &length, NULL, 0);
    if (0 == error) {
        altivec = (hasVectorUnit != 0);
    }
#elif defined(SDL_PLATFORM_LINUX) && defined(__powerpc__) && defined(HAVE_GETAUXVAL)
    altivec = getauxval(AT_HWCAP) & PPC_FEATURE_HAS_ALTIVEC;
#elif defined(SDL_ALTIVEC_BLITTERS) && defined(HAVE_SETJMP)
    static SDL_SpinLock lock = 0; // all threads share the signal handler and jmpbuf
    void (*handler)(int sig);
    SDL_LockSpinlock(&lock);
    handler = signal(SIGILL, illegal_instruction);
    if (setjmp(jmpbuf) == 0) {
        asm volatile("mtspr 256, %0\n\t"
                     "vand %%v0, %%v0, %%v0" ::"r"(-1));
        altivec = 1;
    }
    signal(SIGILL, handler);
    SDL_UnlockSpinlock(&lock);
#endif
#endif
    return altivec;
}

#if (defined(__ARM_ARCH) && (__ARM_ARCH >= 6)) || defined(__aarch64__)
static int CPU_haveARMSIMD(void)
{
    return 1;
}

#elif !defined(__arm__)
static int CPU_haveARMSIMD(void)
{
    return 0;
}

#elif defined(SDL_PLATFORM_LINUX)
static int CPU_haveARMSIMD(void)
{
    int arm_simd = 0;
    int fd;

    fd = open("/proc/self/auxv", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        Elf32_auxv_t aux;
        while (read(fd, &aux, sizeof(aux)) == sizeof(aux)) {
            if (aux.a_type == AT_PLATFORM) {
                const char *plat = (const char *)aux.a_un.a_val;
                if (plat) {
                    arm_simd = SDL_strncmp(plat, "v6l", 3) == 0 ||
                               SDL_strncmp(plat, "v7l", 3) == 0;
                }
            }
        }
        close(fd);
    }
    return arm_simd;
}

#elif defined(SDL_PLATFORM_RISCOS)
static int CPU_haveARMSIMD(void)
{
    _kernel_swi_regs regs;
    regs.r[0] = 0;
    if (_kernel_swi(OS_PlatformFeatures, &regs, &regs) != NULL) {
        return 0;
    }

    if (!(regs.r[0] & (1 << 31))) {
        return 0;
    }

    regs.r[0] = 34;
    regs.r[1] = 29;
    if (_kernel_swi(OS_PlatformFeatures, &regs, &regs) != NULL) {
        return 0;
    }

    return regs.r[0];
}

#elif defined(SDL_PLATFORM_NGAGE)
static int CPU_haveARMSIMD(void)
{
    // The RM920T is based on the ARMv4T architecture and doesn't have SIMD.
    return 0;
}
#else
static int CPU_haveARMSIMD(void)
{
#warning SDL_HasARMSIMD is not implemented for this ARM platform. Write me.
    return 0;
}
#endif

#if defined(SDL_PLATFORM_LINUX) && defined(__arm__) && !defined(HAVE_GETAUXVAL)
static int readProcAuxvForNeon(void)
{
    int neon = 0;
    int fd;

    fd = open("/proc/self/auxv", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        Elf32_auxv_t aux;
        while (read(fd, &aux, sizeof(aux)) == sizeof(aux)) {
            if (aux.a_type == AT_HWCAP) {
                neon = (aux.a_un.a_val & HWCAP_NEON) == HWCAP_NEON;
                break;
            }
        }
        close(fd);
    }
    return neon;
}
#endif

static int CPU_haveNEON(void)
{
/* The way you detect NEON is a privileged instruction on ARM, so you have
   query the OS kernel in a platform-specific way. :/ */
#if defined(SDL_PLATFORM_WINDOWS) && (defined(_M_ARM) || defined(_M_ARM64))
// Visual Studio, for ARM, doesn't define __ARM_ARCH. Handle this first.
// Seems to have been removed
#ifndef PF_ARM_NEON_INSTRUCTIONS_AVAILABLE
#define PF_ARM_NEON_INSTRUCTIONS_AVAILABLE 19
#endif
    // All WinRT ARM devices are required to support NEON, but just in case.
    return IsProcessorFeaturePresent(PF_ARM_NEON_INSTRUCTIONS_AVAILABLE) != 0;
#elif (defined(__ARM_ARCH) && (__ARM_ARCH >= 8)) || defined(__aarch64__)
    return 1; // ARMv8 always has non-optional NEON support.
#elif defined(SDL_PLATFORM_VITA)
    return 1;
#elif defined(SDL_PLATFORM_3DS)
    return 0;
#elif defined(SDL_PLATFORM_NGAGE)
    return 0; // The ARM920T is based on the ARMv4T architecture and doesn't have NEON.
#elif defined(SDL_PLATFORM_APPLE) && defined(__ARM_ARCH) && (__ARM_ARCH >= 7)
    // (note that sysctlbyname("hw.optional.neon") doesn't work!)
    return 1; // all Apple ARMv7 chips and later have NEON.
#elif defined(SDL_PLATFORM_APPLE)
    return 0; // assume anything else from Apple doesn't have NEON.
#elif !defined(__arm__)
    return 0; // not an ARM CPU at all.
#elif defined(HAVE_ELF_AUX_INFO)
    unsigned long hasneon;
    if (elf_aux_info(AT_HWCAP, (void *)&hasneon, (int)sizeof(hasneon)) != 0) {
        hasneon = 0;
    }
    return (hasneon & HWCAP_NEON) == HWCAP_NEON;
#elif (defined(SDL_PLATFORM_LINUX) && defined(HAVE_GETAUXVAL)) || defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_OPENHARMONY)
    return (getauxval(AT_HWCAP) & HWCAP_NEON) == HWCAP_NEON;
#elif defined(SDL_PLATFORM_LINUX)
    return readProcAuxvForNeon();
#elif defined(SDL_PLATFORM_RISCOS)
    // Use the VFPSupport_Features SWI to access the MVFR registers
    {
        _kernel_swi_regs regs;
        regs.r[0] = 0;
        if (_kernel_swi(VFPSupport_Features, &regs, &regs) == NULL) {
            if ((regs.r[2] & 0xFFF000) == 0x111000) {
                return 1;
            }
        }
        return 0;
    }
#elif defined(SDL_PLATFORM_OPENBSD)
    return 1; // OpenBSD only supports ARMv7 CPUs that have NEON.
#elif defined(SDL_PLATFORM_EMSCRIPTEN)
    return 0;
#else
#warning SDL_HasNEON is not implemented for this ARM platform. Write me.
    return 0;
#endif
}

#ifndef AT_HWCAP2
#define AT_HWCAP2 26
#endif
#ifndef HWCAP_SVE
#define HWCAP_SVE (1 << 22)
#endif
#ifndef HWCAP2_SVE2
#define HWCAP2_SVE2 (1 << 1)
#endif
#ifndef HWCAP2_SME
#define HWCAP2_SME (1UL << 23)
#endif

static int CPU_haveSVE2(void)
{
#if defined(SDL_PLATFORM_WINDOWS) && (defined(_M_ARM64) || defined(__aarch64__))
#ifndef PF_ARM_SVE2_INSTRUCTIONS_AVAILABLE
#define PF_ARM_SVE2_INSTRUCTIONS_AVAILABLE 47
#endif
    return IsProcessorFeaturePresent(PF_ARM_SVE2_INSTRUCTIONS_AVAILABLE) != 0;
#elif defined(__aarch64__) && \
    ((defined(SDL_PLATFORM_LINUX) && defined(HAVE_GETAUXVAL)) || defined(SDL_PLATFORM_ANDROID))
    return ((getauxval(AT_HWCAP2) & HWCAP2_SVE2) == HWCAP2_SVE2)
        && ((getauxval(AT_HWCAP) & HWCAP_SVE) == HWCAP_SVE);
#else
    return 0;
#endif
}

static int CPU_haveARMSME(void)
{
#if defined(__aarch64__) && defined(SDL_PLATFORM_APPLE) && defined(HAVE_SYSCTLBYNAME)
    int has_sme = 0;
    size_t len = sizeof(has_sme);
    if (sysctlbyname("hw.optional.arm.FEAT_SME", &has_sme, &len, NULL, 0) == 0 && has_sme != 0) {
        return 1;
    }
    return 0;
#elif defined(__aarch64__) && \
    ((defined(SDL_PLATFORM_LINUX) && defined(HAVE_GETAUXVAL)) || defined(SDL_PLATFORM_ANDROID))
    return (getauxval(AT_HWCAP2) & HWCAP2_SME) == HWCAP2_SME;
#else
    return 0;
#endif
}

static int CPU_haveRISCVRVV(void)
{
#if defined(__riscv) && defined(SDL_PLATFORM_LINUX) && defined(HAVE_GETAUXVAL)
    /* Linux RISC-V AT_HWCAP bit ('V' - 'A') = bit 21 denotes Vector Extension */
    return (getauxval(AT_HWCAP) & (1UL << ('V' - 'A'))) != 0;
#elif defined(__riscv) && defined(__riscv_vector)
    return 1;
#else
    return 0;
#endif
}

static int CPU_readCPUCFG(void)
{
    uint32_t cfg2 = 0;
#if defined __loongarch__
    __asm__ volatile(
        "cpucfg %0, %1 \n\t"
        : "+&r"(cfg2)
        : "r"(CPU_CFG2));
#endif
    return cfg2;
}

#define CPU_haveLSX()  (CPU_readCPUCFG() & CPU_CFG2_LSX)
#define CPU_haveLASX() (CPU_readCPUCFG() & CPU_CFG2_LASX)

#ifdef __e2k__
#ifdef __MMX__
#define CPU_haveMMX() (1)
#else
#define CPU_haveMMX() (0)
#endif
#ifdef __SSE__
#define CPU_haveSSE() (1)
#else
#define CPU_haveSSE() (0)
#endif
#ifdef __SSE2__
#define CPU_haveSSE2() (1)
#else
#define CPU_haveSSE2() (0)
#endif
#ifdef __SSE3__
#define CPU_haveSSE3() (1)
#else
#define CPU_haveSSE3() (0)
#endif
#ifdef __SSE4_1__
#define CPU_haveSSE41() (1)
#else
#define CPU_haveSSE41() (0)
#endif
#ifdef __PCLMUL__
#define CPU_havePCLMULQDQ() (1)
#else
#define CPU_havePCLMULQDQ() (0)
#endif
#ifdef __SSE4_2__
#define CPU_haveSSE42() (1)
#else
#define CPU_haveSSE42() (0)
#endif
#ifdef __AVX__
#define CPU_haveAVX() (1)
#else
#define CPU_haveAVX() (0)
#endif
#ifdef __FMA__
#define CPU_haveFMA3() (1)
#else
#define CPU_haveFMA3() (0)
#endif
#else
#define CPU_haveMMX()       (CPU_CPUIDFeatures[3] & 0x00800000)
#define CPU_haveSSE()       (CPU_CPUIDFeatures[3] & 0x02000000)
#define CPU_haveSSE2()      (CPU_CPUIDFeatures[3] & 0x04000000)
#define CPU_haveSSE3()      (CPU_CPUIDFeatures[2] & 0x00000001)
#define CPU_havePCLMULQDQ() (CPU_CPUIDFeatures[2] & 0x00000002)
#define CPU_haveFMA3()      (CPU_OSSavesYMM && (CPU_CPUIDFeatures[2] & 0x10000000) && (CPU_CPUIDFeatures[2] & 0x00001000))
#define CPU_haveSSE41()     (CPU_CPUIDFeatures[2] & 0x00080000)
#define CPU_haveSSE42()     (CPU_CPUIDFeatures[2] & 0x00100000)
#define CPU_haveAVX()       (CPU_OSSavesYMM && (CPU_CPUIDFeatures[2] & 0x10000000))
#endif

#ifdef __e2k__
inline int
CPU_haveAVX2(void)
{
#ifdef __AVX2__
    return 1;
#else
    return 0;
#endif
}
#else
static int CPU_haveAVX2(void)
{
    if (CPU_OSSavesYMM && (CPU_CPUIDMaxFunction >= 7)) {
        int a, b, c, d;
        (void)a;
        (void)b;
        (void)c;
        (void)d; // compiler warnings...
        cpuid(7, a, b, c, d);
        return b & 0x00000020;
    }
    return 0;
}

static int CPU_haveVPCLMULQDQ(void)
{
    if (CPU_OSSavesYMM && (CPU_CPUIDMaxFunction >= 7)) {
        int a, b, c, d;
        (void)a;
        (void)b;
        (void)c;
        (void)d; // compiler warnings...
        cpuid(7, a, b, c, d);
        // Require both AVX2 (EBX bit 5) and VPCLMULQDQ (ECX bit 10) for 256-bit YMM carry-less multiply
        return ((b & 0x00000020) && (c & 0x00000400)) ? 1 : 0;
    }
    return 0;
}
#endif

#ifdef __e2k__
static inline int
CPU_haveVPCLMULQDQ(void)
{
    return 0;
}
inline int
CPU_haveAVX512F(void)
{
    return 0;
}
static inline int
CPU_haveAVX512BW(void)
{
    return 0;
}
static inline int
CPU_haveAVX512VL(void)
{
    return 0;
}
static inline int
CPU_haveAVX512VBMI(void)
{
    return 0;
}
static inline int
CPU_haveAVX10(void)
{
    return 0;
}
#else
static int CPU_haveAVX512F(void)
{
    if (CPU_OSSavesZMM && (CPU_CPUIDMaxFunction >= 7)) {
        int a, b, c, d;
        (void)a;
        (void)b;
        (void)c;
        (void)d; // compiler warnings...
        cpuid(7, a, b, c, d);
        return b & 0x00010000;
    }
    return 0;
}

static int CPU_haveAVX512BW(void)
{
    if (CPU_OSSavesZMM && (CPU_CPUIDMaxFunction >= 7)) {
        int a, b, c, d;
        (void)a;
        (void)b;
        (void)c;
        (void)d;
        cpuid(7, a, b, c, d);
        return ((Uint32)b & 0x40000000u) != 0;
    }
    return 0;
}

static int CPU_haveAVX512VL(void)
{
    if (CPU_OSSavesZMM && (CPU_CPUIDMaxFunction >= 7)) {
        int a, b, c, d;
        (void)a;
        (void)b;
        (void)c;
        (void)d;
        cpuid(7, a, b, c, d);
        return ((Uint32)b & 0x80000000u) != 0;
    }
    return 0;
}

static int CPU_haveAVX512VBMI(void)
{
    if (CPU_OSSavesZMM && (CPU_CPUIDMaxFunction >= 7)) {
        int a, b, c, d;
        (void)a;
        (void)b;
        (void)c;
        (void)d;
        cpuid(7, a, b, c, d);
        return ((Uint32)c & 0x00000002u) != 0;
    }
    return 0;
}

static int CPU_haveAVX10(void)
{
    if (CPU_OSSavesOpmask && (CPU_CPUIDMaxFunction >= 7)) {
        int a, b, c, d;
        (void)a;
        (void)b;
        (void)c;
        (void)d;
        cpuid_ex(7, 0, a, b, c, d);
        if (a >= 1) {
            cpuid_ex(7, 1, a, b, c, d);
            if (((Uint32)d & 0x00080000u) != 0) {
                if (CPU_CPUIDMaxFunction >= 0x24) {
                    cpuid_ex(0x24, 0, a, b, c, d);
                    return ((Uint32)b & 0xFFu) >= 1u;
                }
                return 1;
            }
        }
    }
    return 0;
}
#endif

static SDL_AtomicInt SDL_NumLogicalCPUCores = { 0 };

int SDL_GetNumLogicalCPUCores(void)
{
    int count = SDL_GetAtomicInt(&SDL_NumLogicalCPUCores);
    if (count <= 0) {
#if defined(HAVE_SYSCONF) && defined(_SC_NPROCESSORS_ONLN)
        if (count <= 0) {
            const long res = sysconf(_SC_NPROCESSORS_ONLN);
            if (res > 0) {
                count = (res > (long)SDL_MAX_SINT32) ? SDL_MAX_SINT32 : (int)res;
            }
        }
#endif
#ifdef HAVE_SYSCTLBYNAME
        if (count <= 0) {
            int ncpu = 0;
            size_t size = sizeof(ncpu);
            if (sysctlbyname("hw.ncpu", &ncpu, &size, NULL, 0) == 0 && ncpu > 0) {
                count = ncpu;
            }
        }
#endif
#if defined(SDL_PLATFORM_WINDOWS)
        if (count <= 0) {
            typedef DWORD (WINAPI *pfnGetActiveProcessorCount)(WORD GroupNumber);
            HMODULE kernel32 = GetModuleHandle(TEXT("kernel32.dll"));
            if (kernel32) {
                pfnGetActiveProcessorCount pGetActiveProcessorCount = (pfnGetActiveProcessorCount)GetProcAddress(kernel32, "GetActiveProcessorCount");
                if (pGetActiveProcessorCount) {
                    const DWORD active = pGetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
                    if (active > 0) {
                        count = (active > (DWORD)SDL_MAX_SINT32) ? SDL_MAX_SINT32 : (int)active;
                    }
                }
            }
        }
        if (count <= 0) {
            SYSTEM_INFO info;
            GetSystemInfo(&info);
            if (info.dwNumberOfProcessors > 0) {
                count = (info.dwNumberOfProcessors > (DWORD)SDL_MAX_SINT32) ? SDL_MAX_SINT32 : (int)info.dwNumberOfProcessors;
            }
        }
#endif
#ifdef SDL_PLATFORM_3DS
        if (count <= 0) {
            bool isNew3DS = false;
            APT_CheckNew3DS(&isNew3DS);
            // 1 core is always dedicated to the OS
            // Meaning that the New3DS has 3 available core, and the Old3DS only one.
            count = isNew3DS ? 4 : 2;
        }
#endif
        // There has to be at least 1, right? :)
        if (count <= 0) {
            count = 1;
        }
        SDL_SetAtomicInt(&SDL_NumLogicalCPUCores, count);
    }
    return count;
}

#ifdef __e2k__
inline const char *
SDL_GetCPUType(void)
{
    static char SDL_CPUType[13];

    SDL_strlcpy(SDL_CPUType, "E2K MACHINE", sizeof(SDL_CPUType));

    return SDL_CPUType;
}
#else
// Oh, such a sweet sweet trick, just not very useful. :)
static const char *SDL_GetCPUType(void)
{
    static SDL_SpinLock lock = 0;
    static char SDL_CPUType[13];

    SDL_LockSpinlock(&lock);
    if (!SDL_CPUType[0]) {
        int i = 0;

        CPU_calcCPUIDFeatures();
        if (CPU_CPUIDMaxFunction > 0) { // do we have CPUID at all?
            int a, b, c, d;
            cpuid(0x00000000, a, b, c, d);
            (void)a;
            SDL_CPUType[i++] = (char)(b & 0xff);
            b >>= 8;
            SDL_CPUType[i++] = (char)(b & 0xff);
            b >>= 8;
            SDL_CPUType[i++] = (char)(b & 0xff);
            b >>= 8;
            SDL_CPUType[i++] = (char)(b & 0xff);

            SDL_CPUType[i++] = (char)(d & 0xff);
            d >>= 8;
            SDL_CPUType[i++] = (char)(d & 0xff);
            d >>= 8;
            SDL_CPUType[i++] = (char)(d & 0xff);
            d >>= 8;
            SDL_CPUType[i++] = (char)(d & 0xff);

            SDL_CPUType[i++] = (char)(c & 0xff);
            c >>= 8;
            SDL_CPUType[i++] = (char)(c & 0xff);
            c >>= 8;
            SDL_CPUType[i++] = (char)(c & 0xff);
            c >>= 8;
            SDL_CPUType[i++] = (char)(c & 0xff);
        }
        if (!SDL_CPUType[0]) {
            SDL_strlcpy(SDL_CPUType, "Unknown", sizeof(SDL_CPUType));
        }
    }
    SDL_UnlockSpinlock(&lock);
    return SDL_CPUType;
}
#endif

#if 0
!!! FIXME: Not used at the moment. */
#ifdef __e2k__
inline const char *
SDL_GetCPUName(void)
{
    static char SDL_CPUName[48];

    SDL_strlcpy(SDL_CPUName, __builtin_cpu_name(), sizeof(SDL_CPUName));

    return SDL_CPUName;
}
#else
static const char *SDL_GetCPUName(void)
{
    static char SDL_CPUName[48];

    if (!SDL_CPUName[0]) {
        int i = 0;
        int a, b, c, d;

        CPU_calcCPUIDFeatures();
        if (CPU_CPUIDMaxFunction > 0) { // do we have CPUID at all?
            cpuid(0x80000000, a, b, c, d);
            if (a >= 0x80000004) {
                cpuid(0x80000002, a, b, c, d);
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                cpuid(0x80000003, a, b, c, d);
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                cpuid(0x80000004, a, b, c, d);
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(a & 0xff);
                a >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(b & 0xff);
                b >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(c & 0xff);
                c >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
                SDL_CPUName[i++] = (char)(d & 0xff);
                d >>= 8;
            }
        }
        if (!SDL_CPUName[0]) {
            SDL_strlcpy(SDL_CPUName, "Unknown", sizeof(SDL_CPUName));
        }
    }
    return SDL_CPUName;
}
#endif
#endif

static SDL_AtomicInt SDL_CPUCacheLineSize = { 0 };

int SDL_GetCPUCacheLineSize(void)
{
    int cacheline_size = SDL_GetAtomicInt(&SDL_CPUCacheLineSize);
    if (cacheline_size > 0) {
        return cacheline_size;
    }

    const char *cpuType = SDL_GetCPUType();
    cacheline_size = SDL_CACHELINE_SIZE; // initial guess
    int a, b, c, d;
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    if (SDL_strcmp(cpuType, "GenuineIntel") == 0 || SDL_strcmp(cpuType, "CentaurHauls") == 0 || SDL_strcmp(cpuType, "  Shanghai  ") == 0) {
        if (CPU_CPUIDMaxFunction >= 1) {
            cpuid(0x00000001, a, b, c, d);
            cacheline_size = ((b >> 8) & 0xff) * 8;
        }
    } else if (SDL_strcmp(cpuType, "AuthenticAMD") == 0 || SDL_strcmp(cpuType, "HygonGenuine") == 0) {
        if (CPU_CPUIDMaxFunction > 0) {
            cpuid(0x80000000, a, b, c, d);
            if ((Uint32)a >= 0x80000005u) {
                cpuid(0x80000005, a, b, c, d);
                cacheline_size = c & 0xff;
            }
        }
    } else {
        int detected = 0;
#if defined(HAVE_SYSCONF) && defined(_SC_LEVEL1_DCACHE_LINESIZE)
        {
            const long res = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
            if (res > 0 && res <= (long)SDL_MAX_SINT32) {
                detected = (int)res;
            }
        }
#endif
#if defined(SDL_PLATFORM_LINUX)
        if (detected <= 0) {
            FILE *f = fopen("/sys/devices/system/cpu/cpu0/cache/index0/coherency_line_size", "r");
            if (f) {
                int size = 0;
                if (fscanf(f, "%d", &size) == 1 && size > 0) {
                    detected = size;
                }
                fclose(f);
            }
        }
#elif defined(__FREEBSD__) && defined(CACHE_LINE_SIZE)
        if (detected <= 0) {
            detected = CACHE_LINE_SIZE;
        }
#endif
        if (detected > 0) {
            cacheline_size = detected;
        }
    }
    if (cacheline_size <= 0) {
        cacheline_size = SDL_CACHELINE_SIZE;
    }
    SDL_SetAtomicInt(&SDL_CPUCacheLineSize, cacheline_size);
    return cacheline_size;
}

#define SDL_CPUFEATURES_RESET_VALUE 0xFFFFFFFF

static SDL_AtomicU32 SDL_CPUFeatures = { SDL_CPUFEATURES_RESET_VALUE };

static bool ref_string_equals(const char *ref, const char *test, const char *end_test) {
    size_t len_test = end_test - test;
    return SDL_strncmp(ref, test, len_test) == 0 && ref[len_test] == '\0' && (test[len_test] == '\0' || test[len_test] == ',');
}

static Uint32 SDLCALL SDL_CPUFeatureMaskFromHint(void)
{
    Uint32 result_mask = SDL_CPUFEATURES_RESET_VALUE;

    const char *hint = SDL_GetHint(SDL_HINT_CPU_FEATURE_MASK);

    if (hint) {
        for (const char *spot = hint, *next; *spot; spot = next) {
            const char *end = SDL_strchr(spot, ',');
            Uint32 spot_mask;
            bool add_spot_mask = true;
            if (end) {
                next = end + 1;
            } else {
                size_t len = SDL_strlen(spot);
                end = spot + len;
                next = end;
            }
            if (spot[0] == '+') {
                add_spot_mask = true;
                spot += 1;
            } else if (spot[0] == '-') {
                add_spot_mask = false;
                spot += 1;
            }
            if (ref_string_equals("all", spot, end)) {
                spot_mask = SDL_CPUFEATURES_RESET_VALUE;
            } else if (ref_string_equals("altivec", spot, end)) {
                spot_mask = CPU_HAS_ALTIVEC;
            } else if (ref_string_equals("mmx", spot, end)) {
                spot_mask = CPU_HAS_MMX;
            } else if (ref_string_equals("sse", spot, end)) {
                spot_mask = CPU_HAS_SSE;
            } else if (ref_string_equals("sse2", spot, end)) {
                spot_mask = CPU_HAS_SSE2;
            } else if (ref_string_equals("sse3", spot, end)) {
                spot_mask = CPU_HAS_SSE3;
            } else if (ref_string_equals("sse41", spot, end)) {
                spot_mask = CPU_HAS_SSE41 | CPU_HAS_PCLMULQDQ;
            } else if (ref_string_equals("sse42", spot, end)) {
                spot_mask = CPU_HAS_SSE42;
            } else if (ref_string_equals("pclmul", spot, end) || ref_string_equals("pclmulqdq", spot, end)) {
                spot_mask = CPU_HAS_PCLMULQDQ | CPU_HAS_VPCLMULQDQ;
            } else if (ref_string_equals("vpclmulqdq", spot, end)) {
                spot_mask = CPU_HAS_VPCLMULQDQ;
            } else if (ref_string_equals("avx", spot, end)) {
                spot_mask = CPU_HAS_AVX;
            } else if (ref_string_equals("avx2", spot, end)) {
                spot_mask = CPU_HAS_AVX2 | CPU_HAS_FMA3 | CPU_HAS_VPCLMULQDQ;
            } else if (ref_string_equals("fma", spot, end) || ref_string_equals("fma3", spot, end)) {
                spot_mask = CPU_HAS_FMA3;
            } else if (ref_string_equals("avx512f", spot, end)) {
                spot_mask = CPU_HAS_AVX512F;
            } else if (ref_string_equals("avx512bw", spot, end)) {
                spot_mask = CPU_HAS_AVX512BW;
            } else if (ref_string_equals("avx512vl", spot, end)) {
                spot_mask = CPU_HAS_AVX512VL;
            } else if (ref_string_equals("avx512vbmi", spot, end)) {
                spot_mask = CPU_HAS_AVX512VBMI;
            } else if (ref_string_equals("avx10", spot, end)) {
                spot_mask = CPU_HAS_AVX10;
            } else if (ref_string_equals("arm-simd", spot, end)) {
                spot_mask = CPU_HAS_ARM_SIMD;
            } else if (ref_string_equals("neon", spot, end)) {
                spot_mask = CPU_HAS_NEON;
            } else if (ref_string_equals("lsx", spot, end)) {
                spot_mask = CPU_HAS_LSX;
            } else if (ref_string_equals("lasx", spot, end)) {
                spot_mask = CPU_HAS_LASX;
            } else if (ref_string_equals("sve2", spot, end)) {
                spot_mask = CPU_HAS_SVE2;
            } else if (ref_string_equals("sme", spot, end)) {
                spot_mask = CPU_HAS_ARM_SME;
            } else if (ref_string_equals("rvv", spot, end)) {
                spot_mask = CPU_HAS_RISCV_RVV;
            } else {
                // Ignore unknown/incorrect cpu feature(s)
                continue;
            }
            if (add_spot_mask) {
                result_mask |= spot_mask;
            } else {
                result_mask &= ~spot_mask;
            }
        }
    }
    return result_mask;
}

static Uint32 CPU_AlignmentFromFeatures(Uint32 features)
{
    Uint32 alignment = sizeof(void *); // a good safe base value

    if (features & CPU_HAS_MMX) {
        alignment = SDL_max(alignment, 8u);
    }
    if (features & (CPU_HAS_ALTIVEC | CPU_HAS_SSE | CPU_HAS_SSE2 | CPU_HAS_SSE3 |
                    CPU_HAS_SSE41 | CPU_HAS_PCLMULQDQ | CPU_HAS_SSE42 |
                    CPU_HAS_ARM_SIMD | CPU_HAS_NEON | CPU_HAS_LSX | CPU_HAS_SVE2)) {
        alignment = SDL_max(alignment, 16u);
    }
    if (features & (CPU_HAS_AVX | CPU_HAS_AVX2 | CPU_HAS_FMA3 | CPU_HAS_VPCLMULQDQ |
                    CPU_HAS_LASX | CPU_HAS_RISCV_RVV)) {
        alignment = SDL_max(alignment, 32u);
    }
    if (features & (CPU_HAS_AVX512F | CPU_HAS_AVX512BW | CPU_HAS_AVX512VL |
                    CPU_HAS_AVX512VBMI | CPU_HAS_AVX10 | CPU_HAS_ARM_SME)) {
        alignment = SDL_max(alignment, 64u);
    }
    return alignment;
}

static Uint32 SDL_GetCPUFeatures(void)
{
    Uint32 features = SDL_GetAtomicU32(&SDL_CPUFeatures);

    if (features == SDL_CPUFEATURES_RESET_VALUE) {
        CPU_calcCPUIDFeatures();
        features = 0;
        if (CPU_haveAltiVec()) {
            features |= CPU_HAS_ALTIVEC;
        }
        if (CPU_haveMMX()) {
            features |= CPU_HAS_MMX;
        }
        if (CPU_haveSSE()) {
            features |= CPU_HAS_SSE;
        }
        if (CPU_haveSSE2()) {
            features |= CPU_HAS_SSE2;
        }
        if (CPU_haveSSE3()) {
            features |= CPU_HAS_SSE3;
        }
        if (CPU_haveSSE41()) {
            features |= CPU_HAS_SSE41;
        }
        if (CPU_havePCLMULQDQ()) {
            features |= CPU_HAS_PCLMULQDQ;
        }
        if (CPU_haveSSE42()) {
            features |= CPU_HAS_SSE42;
        }
        if (CPU_haveAVX()) {
            features |= CPU_HAS_AVX;
        }
        if (CPU_haveAVX2()) {
            features |= CPU_HAS_AVX2;
        }
        if (CPU_haveFMA3()) {
            features |= CPU_HAS_FMA3;
        }
        if (CPU_haveVPCLMULQDQ()) {
            features |= CPU_HAS_VPCLMULQDQ;
        }
        if (CPU_haveAVX512F()) {
            features |= CPU_HAS_AVX512F;
        }
        if (CPU_haveAVX512BW()) {
            features |= CPU_HAS_AVX512BW;
        }
        if (CPU_haveAVX512VL()) {
            features |= CPU_HAS_AVX512VL;
        }
        if (CPU_haveAVX512VBMI()) {
            features |= CPU_HAS_AVX512VBMI;
        }
        if (CPU_haveAVX10()) {
            features |= CPU_HAS_AVX10;
        }
        if (CPU_haveARMSIMD()) {
            features |= CPU_HAS_ARM_SIMD;
        }
        if (CPU_haveNEON()) {
            features |= CPU_HAS_NEON;
        }
        if (CPU_haveLSX()) {
            features |= CPU_HAS_LSX;
        }
        if (CPU_haveLASX()) {
            features |= CPU_HAS_LASX;
        }
        if (CPU_haveSVE2()) {
            features |= CPU_HAS_SVE2;
        }
        if (CPU_haveARMSME()) {
            features |= CPU_HAS_ARM_SME;
        }
        if (CPU_haveRISCVRVV()) {
            features |= CPU_HAS_RISCV_RVV;
        }
        features &= SDL_CPUFeatureMaskFromHint();

        // Other threads may be here at the same time, so publish the final masked bitmask atomically.
        SDL_SetAtomicU32(&SDL_CPUFeatures, features);
    }
    return features;
}

void SDL_QuitCPUInfo(void) {
    SDL_SetAtomicU32(&SDL_CPUFeatures, SDL_CPUFEATURES_RESET_VALUE);
    SDL_SetAtomicInt(&SDL_CPUCacheLineSize, 0);
    SDL_QuitSIMDDispatch();
}

#define CPU_FEATURE_AVAILABLE(f) ((SDL_GetCPUFeatures() & (f)) ? true : false)

bool SDL_HasAltiVec(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_ALTIVEC);
}

bool SDL_HasMMX(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_MMX);
}

bool SDL_HasSSE(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_SSE);
}

bool SDL_HasSSE2(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_SSE2);
}

bool SDL_HasSSE3(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_SSE3);
}

bool SDL_HasSSE41(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_SSE41);
}

bool SDL_HasSSE42(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_SSE42);
}

bool SDL_HasAVX(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_AVX);
}

bool SDL_HasAVX2(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_AVX2);
}

bool SDL_HasAVX512F(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_AVX512F);
}

bool SDL_HasAVX512BW(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_AVX512BW);
}

bool SDL_HasAVX512VL(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_AVX512VL);
}

bool SDL_HasAVX512VBMI(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_AVX512VBMI);
}

bool SDL_HasAVX10(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_AVX10);
}

bool SDL_HasARMSIMD(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_ARM_SIMD);
}

bool SDL_HasNEON(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_NEON);
}

bool SDL_HasLSX(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_LSX);
}

bool SDL_HasLASX(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_LASX);
}

bool SDL_HasSVE2(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_SVE2);
}

bool SDL_HasARMSME(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_ARM_SME);
}

bool SDL_HasRISCVRVV(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_RISCV_RVV);
}

bool SDL_HasFMA3(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_FMA3);
}

bool SDL_HasPCLMULQDQ(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_PCLMULQDQ);
}

bool SDL_HasVPCLMULQDQ(void)
{
    return CPU_FEATURE_AVAILABLE(CPU_HAS_VPCLMULQDQ);
}

static SDL_AtomicInt SDL_SystemRAM = { -1 };

int SDL_GetSystemRAM(void)
{
    int ram = SDL_GetAtomicInt(&SDL_SystemRAM);
    if (ram < 0) {
        Uint64 ram_mb = 0;
#if defined(HAVE_SYSCONF) && defined(_SC_PHYS_PAGES) && defined(_SC_PAGESIZE)
        if (ram_mb == 0) {
            const long pages = sysconf(_SC_PHYS_PAGES);
            const long page_size = sysconf(_SC_PAGESIZE);
            if (pages > 0 && page_size > 0) {
                const Uint64 upages = (Uint64)pages;
                const Uint64 upsize = (Uint64)page_size;
                if (upages <= (SDL_MAX_UINT64 / upsize)) {
                    ram_mb = (upages * upsize) / (1024u * 1024u);
                } else {
                    ram_mb = (upages / (1024u * 1024u)) * upsize;
                }
            }
        }
#endif
#ifdef HAVE_SYSCTLBYNAME
        if (ram_mb == 0) {
#ifdef HW_PHYSMEM64
            // (64-bit): NetBSD since 2003, OpenBSD
            int mib[2] = { CTL_HW, HW_PHYSMEM64 };
#elif defined(HW_REALMEM)
            // (64-bit): FreeBSD since 2005, DragonFly
            int mib[2] = { CTL_HW, HW_REALMEM };
#elif defined(HW_MEMSIZE)
            // (64-bit): Darwin
            int mib[2] = { CTL_HW, HW_MEMSIZE };
#else
            // (32-bit): very old BSD, might only report up to 2 GiB
            int mib[2] = { CTL_HW, HW_PHYSMEM };
#endif // HW_PHYSMEM64
            Uint64 memsize = 0;
            size_t len = sizeof(memsize);

            if (sysctl(mib, 2, &memsize, &len, NULL, 0) == 0) {
                ram_mb = memsize / (1024u * 1024u);
            }
        }
#endif
#if defined(SDL_PLATFORM_WINDOWS)
        if (ram_mb == 0) {
            MEMORYSTATUSEX stat;
            stat.dwLength = sizeof(stat);
            if (GlobalMemoryStatusEx(&stat)) {
                ram_mb = stat.ullTotalPhys / (1024u * 1024u);
            }
        }
#endif
#ifdef SDL_PLATFORM_RISCOS
        if (ram_mb == 0) {
            _kernel_swi_regs regs;
            regs.r[0] = 0x108;
            if (_kernel_swi(OS_Memory, &regs, &regs) == NULL) {
                ram_mb = ((Uint64)(Uint32)regs.r[1] * (Uint64)(Uint32)regs.r[2]) / (1024u * 1024u);
            }
        }
#endif
#ifdef SDL_PLATFORM_3DS
        if (ram_mb == 0) {
            // The New3DS has 255MiB, the Old3DS 127MiB
            ram_mb = (Uint64)osGetMemRegionSize(MEMREGION_ALL) / (1024u * 1024u);
        }
#endif
#ifdef SDL_PLATFORM_VITA
        if (ram_mb == 0) {
            /* Vita has 512MiB on SoC, that's split into 256MiB(+109MiB in extended memory mode) for app
               +26MiB of physically continuous memory, +112MiB of CDRAM(VRAM) + system reserved memory. */
            ram_mb = 512u;
        }
#endif
#ifdef SDL_PLATFORM_PS2
        if (ram_mb == 0) {
            // PlayStation 2 has 32MiB however there are some special models with 64 and 128
            ram_mb = (Uint64)GetMemorySize() / (1024u * 1024u);
        }
#endif
#ifdef SDL_PLATFORM_HAIKU
        if (ram_mb == 0) {
            system_info info;
            if (get_system_info(&info) == B_OK) {
                /* To have an accurate amount, we also take in account the inaccessible pages (aka ignored)
                  which is a bit handier compared to the legacy system's api (i.e. used_pages).*/
                const double mb = SDL_round((info.max_pages + (info.ignored_pages > 0 ? info.ignored_pages : 0)) * B_PAGE_SIZE / 1048576.0);
                if (mb > 0.0) {
                    ram_mb = (Uint64)mb;
                }
            }
        }
#endif
        ram = (ram_mb > (Uint64)SDL_MAX_SINT32) ? SDL_MAX_SINT32 : (int)ram_mb;
        SDL_SetAtomicInt(&SDL_SystemRAM, ram);
    }
    return ram;
}


static SDL_AtomicInt SDL_SystemPageSize = { -1 };

int SDL_GetSystemPageSize(void)
{
    int pagesize = SDL_GetAtomicInt(&SDL_SystemPageSize);
    if (pagesize < 0) {
#ifdef SDL_PLATFORM_SYSTEM_PAGE_SIZE_PRIVATE  // consoles will define this in a platform-specific internal header.
        pagesize = SDL_PLATFORM_SYSTEM_PAGE_SIZE_PRIVATE;
#endif
#ifdef SDL_PLATFORM_3DS
        pagesize = 4096;  // It's an ARM11 CPU; I assume this is 4K.
#endif
#ifdef SDL_PLATFORM_VITA
        pagesize = 4096;  // It's an ARMv7 CPU; I assume this is 4K.
#endif
#ifdef SDL_PLATFORM_PS2
        pagesize = 4096;  // It's a MIPS R5900 CPU; I assume this is 4K.
#endif
#if defined(HAVE_SYSCONF) && (defined(_SC_PAGESIZE) || defined(_SC_PAGE_SIZE))
        if (pagesize <= 0) {
            #if defined(_SC_PAGE_SIZE)
            const long res = sysconf(_SC_PAGE_SIZE);
            #else
            const long res = sysconf(_SC_PAGESIZE);
            #endif
            if (res > 0 && res <= (long)SDL_MAX_SINT32) {
                pagesize = (int)res;
            }
        }
#endif
#if defined(HAVE_SYSCTLBYNAME) && defined(HW_PAGESIZE)
        if (pagesize <= 0) {
            // NetBSD, OpenBSD, FreeBSD, Darwin...everything agrees to use HW_PAGESIZE.
            int mib[2] = { CTL_HW, HW_PAGESIZE };
            int ps = 0;
            size_t len = sizeof(ps);

            if (sysctl(mib, 2, &ps, &len, NULL, 0) == 0 && ps > 0) {
                pagesize = ps;
            }
        }
#endif
#ifdef USE_GETPAGESIZE
        if (pagesize <= 0) {
            pagesize = getpagesize();
        }
#endif
#if defined(SDL_PLATFORM_WINDOWS)
        if (pagesize <= 0) {
            SYSTEM_INFO sysinfo;
            GetSystemInfo(&sysinfo);
            if (sysinfo.dwPageSize > 0 && sysinfo.dwPageSize <= (DWORD)SDL_MAX_SINT32) {
                pagesize = (int)sysinfo.dwPageSize;
            }
        }
#endif
        if (pagesize < 0) {  // in case we got a weird result somewhere, or no better information, force it to 0.
            pagesize = 0;  // unknown page size, sorry.
        }
        SDL_SetAtomicInt(&SDL_SystemPageSize, pagesize);
    }
    return pagesize;
}


size_t SDL_GetSIMDAlignment(void)
{
    const Uint32 alignment = CPU_AlignmentFromFeatures(SDL_GetCPUFeatures());
    SDL_assert(alignment != 0);
    return (size_t)alignment;
}
