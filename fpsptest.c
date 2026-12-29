// SPDX-License-Identifier: 0BSD
//
// Tests the 68040/68060 support library: instructions the FPU lacks, a
// denormal operand, the 64-bit mulu.l (emulated on the 68060), and an
// overflow with OVFL enabled in fmul (done by the FPU) and in fetox (done by
// the library), each of which must reach the task's trap handler once.
//
// Usage: fpsptest [CLEAR]
// The trap handler records the FPU state frame it finds. With CLEAR, it
// clears a pending exception before returning: on a 68060 it sets the frame
// to idle, as Motorola's 060SP sample exits do; on a 68040 it restores a null
// frame instead, which resets the FPU.
#include <float.h>
#include <stdio.h>
#include <exec/execbase.h>
#include <proto/dos.h>
#include <proto/exec.h>

enum { CLEAR_NONE, CLEAR_060, CLEAR_040 };

// Printed as the first line of the output, and found by the Version command.
// Raise it with every change to the cases or to what is printed.
static const char version[] = "$VER: fpsptest 1.0 (29.12.2026)";

volatile unsigned long trap_num, trap_count, fsave_size;
volatile unsigned long fsave_frame[64];
volatile unsigned long saved_regs[3];
volatile unsigned char clear_mode, cpu_060;

// tc_TrapCode: entered in supervisor mode with the trap number on top of the
// exception frame. Copies the FPU state frame to fsave_frame, clears the
// pending exception as clear_mode says, and disables FPU exceptions before
// the rte.
void trap_handler(void);
__asm__(
    "    .text\n"
    "    .even\n"
    "    .globl _trap_handler\n"
    "_trap_handler:\n"
    "    move.l (%sp)+,_trap_num\n"
    "    addq.l #1,_trap_count\n"
    "    fsave -(%sp)\n"
    "    movem.l %d0/%a0-%a1,_saved_regs\n"
    "    move.l %sp,%a0\n"
    "    lea _fsave_frame,%a1\n"
    "    moveq #8,%d0\n"               // a 68060 frame is always 12 bytes
    "    tst.b _cpu_060\n"
    "    bne.s 4f\n"
    "    move.b 1(%a0),%d0\n"          // others give the size after the first long
    "4:  move.l %d0,_fsave_size\n"
    "    lsr.w #2,%d0\n"
    "1:  move.l (%a0)+,(%a1)+\n"
    "    dbra %d0,1b\n"
    "    move.b _clear_mode,%d0\n"
    "    beq.s 3f\n"
    "    subq.b #1,%d0\n"
    "    bne.s 2f\n"
    "    move.w #0x6000,2(%sp)\n"      // 68060: idle frame
    "    bra.s 3f\n"
    "2:  moveq #0,%d0\n"               // 68040: drop the frame, restore a null one
    "    move.b 1(%sp),%d0\n"
    "    addq.l #4,%d0\n"
    "    add.l %d0,%sp\n"
    "    clr.l -(%sp)\n"
    "3:  frestore (%sp)+\n"
    "    movem.l _saved_regs,%d0/%a0-%a1\n"
    "    fmove.l #0,%fpcr\n"
    "    rte\n");

static long double fsin(long double x)
{
    long double r;
    __asm__ volatile("fsin.x %1,%0" : "=f"(r) : "f"(x));
    return r;
}

static long double fetox(long double x)
{
    long double r;
    __asm__ volatile("fetox.x %1,%0" : "=f"(r) : "f"(x));
    return r;
}

static void overflow_trap(const char *name, bool emulated)
{
    volatile long double big = LDBL_MAX, r;

    trap_num = trap_count = fsave_size = fsave_frame[0] = 0;
    printf("%s overflow with OVFL enabled...\n", name);
    fflush(stdout);
    __asm__ volatile("fmove.l %0,%%fpcr" : : "d"(0x1000));
    r = emulated ? fetox(100000.0L) : big * big;
    __asm__ volatile("fmove.l %0,%%fpcr" : : "d"(0));
    printf("%s overflow with OVFL enabled: trap %lu, %lu time(s), fsave $%08lx\n",
           name, trap_num, trap_count, fsave_frame[0]);
    for (unsigned long i = 1; i <= fsave_size / 4; i++) {
        printf("%s$%08lx", i % 8 == 1 ? "  frame:" : " ", fsave_frame[i]);
        if (i % 8 == 0 || i == fsave_size / 4) {
            printf("\n");
        }
    }
    fflush(stdout);
    (void) r;
}

int main(void)
{
    LONG clear = 0;
    struct RDArgs *args = ReadArgs((CONST_STRPTR) "CLEAR/S", &clear, nullptr);

    if (args == nullptr) {
        PrintFault(IoErr(), (CONST_STRPTR) "fpsptest");
        return 20;
    }
    FreeArgs(args);

    volatile long double big = LDBL_MAX, tiny = LDBL_MIN;
    volatile double denorm = DBL_MIN / 4;
    unsigned long hi, lo = 0xffffffff;

    printf("%s\n", version + 6);
    printf("AttnFlags $%04x\n", SysBase->AttnFlags);
    printf("fsin(1) = %.15f\n", (double) fsin(1.0L));
    printf("fetox(1) = %.15f\n", (double) fetox(1.0L));
    printf("denormal * 2 = %g\n", (double) (denorm * 2));
    denorm = -denorm;
    printf("-denormal * 2 = %g\n", (double) (denorm * 2));
    printf("LDBL_MAX / LDBL_MIN = %g\n", (double) (big / tiny));
    __asm__ volatile("mulu.l %2,%0:%1" : "=d"(hi), "+d"(lo) : "d"(0xffffffffUL));
    printf("$ffffffff * $ffffffff = $%08lx%08lx\n", hi, lo);

    UWORD attn = SysBase->AttnFlags;

    cpu_060 = (attn & AFF_68060) != 0;
    if (!clear) {
        clear_mode = CLEAR_NONE;
    } else if (attn & AFF_68060) {
        clear_mode = CLEAR_060;
    } else if (attn & AFF_68040) {
        clear_mode = CLEAR_040;
    }
    printf("trap handler clears the pending exception: %s\n",
           clear_mode == CLEAR_060 ? "yes, idle frame" :
           clear_mode == CLEAR_040 ? "yes, null frame" : "no");
    fflush(stdout);

    struct Task *me = FindTask(nullptr);
    APTR old_trap = me->tc_TrapCode;

    me->tc_TrapCode = (APTR) trap_handler;
    overflow_trap("fmul", false);
    overflow_trap("fetox", true);
    me->tc_TrapCode = old_trap;
    return 0;
}
