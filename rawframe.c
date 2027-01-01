// SPDX-License-Identifier: 0BSD
//
// Prints the exception frames the CPU and FPU give with no 68040.library or
// 68060.library loaded, for each of these:
//
//   fmul overflow with OVFL enabled   vector 53 on every FPU
//   denormal operand                  vector 55 on a 68040/68060, no trap on a 68881/68882
//   fetox                             vector 11 on a 68040/68060, no trap on a 68881/68882
//   ftrapeq, condition true           vector 7, or vector 11 on a 68060
//   64-bit divu.l                     vector 61 on a 68060, no trap elsewhere
//
// For each, the trap handler records the CPU exception frame and the FPU
// state frame, discards the FPU state by restoring a null frame, and resumes
// after the instruction. The first three cases run three times: alone, after
// an fadd and after an fdiv. Frame fields that differ between these runs hold
// stale data from earlier instructions. The denormal operand and fetox cases
// then run again with their first operand loaded by fmove.x instead of
// fmove.l, to find the fields that come from that load.
//
// The last cases show which exception an frestore makes pending when the
// frame has an underflow or an overflow with an inexact result, and FPCR
// enables only inexact. On the first trap, their handler restores the frame
// it saved and returns to the same instruction; the second trap is recorded
// as above, and the first frame is printed after it. The FPSP clears the
// NMNEXC and NMCEXC bits of such a frame, so each case runs once like that
// and once with the frame unchanged. fmul gives an E3 frame, fmove an E1
// frame, which has two NMCEXC bits for the exception: two more runs clear one
// of them at a time. The last cases restore a frame as the FPSP builds it
// when it wants the CPU to take a disabled overflow: no NMCEXC bits, OVFL in
// the shadow FPSR. First from an inexact underflow, then from an exact one,
// where an inexact trap can only come from that overflow.
//
// Run it booted without SetPatch (no startup-sequence), so no CPU library
// handles these exceptions first. Without SetPatch, exec may not report the
// 68060 or its FPU in AttnFlags, so the program finds out by trying: only a
// 68060 has a PCR, and an FPU instruction traps without an FPU. The ROM of a
// CPU card can leave the FPU of a 68060 disabled in the PCR; the program
// then enables it for the run.
//
// No startup code, so no C runtime checks the CPU before main. The Makefile
// has the options this needs.

// The entry point: the first code in the file, ahead of the functions the
// headers emit, hence -fno-toplevel-reorder.
__asm__(
    "    .text\n"
    "    jra _entry\n");

#include <exec/execbase.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#define PRINT(fmt, ...) Printf((CONST_STRPTR) (fmt) __VA_OPT__(,) __VA_ARGS__)

// Printed as the first line of the output, and found by the Version command.
// The Makefile takes it from git: the cases and what is printed change
// between releases.
static const char version[] = "$VER: rawframe " VERSION " (" DATE ")";

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;

// All variables come before the asm blocks: the compiler does not see their
// section changes.
volatile ULONG trap_num, trap_count, fsave_size, resume_pc, pcr;
volatile UBYTE have_pcr;
volatile ULONG exc_frame[4];
volatile ULONG fsave_frame[64];
volatile ULONG saved_regs[4];
volatile UBYTE cpu_060;
volatile UWORD nmexc_keep;
volatile UBYTE shadow_mode;
volatile ULONG restore_fpcr;
volatile ULONG first_trap_num;
volatile ULONG first_frame[25];

enum { SHADOW_NONE, SHADOW_S, SHADOW_NO_S, SHADOW_FRAME_ONLY, SHADOW_FPSR_ONLY };

// tc_TrapCode: entered in supervisor mode with the trap number on top of the
// exception frame. A 68060 FPU state frame is always 12 bytes, for fsave and
// frestore, null frames included; the others give their size after the
// first long in byte 1, and a null frame is one long.
void trap_handler(void);
__asm__(
    "    .text\n"
    "    .even\n"
    "    .globl _trap_handler\n"
    "_trap_handler:\n"
    "    move.l (%sp)+,_trap_num\n"
    "    addq.l #1,_trap_count\n"
    "    move.l (%sp),_exc_frame\n"        // SR, PC, format word, ...
    "    move.l 4(%sp),_exc_frame+4\n"
    "    move.l 8(%sp),_exc_frame+8\n"
    "    move.l 12(%sp),_exc_frame+12\n"
    "    fsave -(%sp)\n"
    "    movem.l %d0/%a0-%a1,_saved_regs\n"
    "    moveq #8,%d0\n"
    "    tst.b _cpu_060\n"
    "    bne.s 2f\n"
    "    moveq #0,%d0\n"
    "    move.b 1(%sp),%d0\n"
    "2:  move.l %d0,_fsave_size\n"
    "    move.l %sp,%a0\n"
    "    lea _fsave_frame,%a1\n"
    "    lsr.w #2,%d0\n"
    "1:  move.l (%a0)+,(%a1)+\n"
    "    dbra %d0,1b\n"
    "    move.l _fsave_size,%d0\n"         // drop the frame
    "    addq.l #4,%d0\n"
    "    add.l %d0,%sp\n"
    "    clr.l -(%sp)\n"                   // a null frame resets the FPU
    "    tst.b _cpu_060\n"
    "    beq.s 3f\n"
    "    clr.l -(%sp)\n"                   // 12 bytes on a 68060
    "    clr.l -(%sp)\n"
    "3:  frestore (%sp)+\n"
    "    move.l _resume_pc,2(%sp)\n"
    "    movem.l _saved_regs,%d0/%a0-%a1\n"
    "    rte\n");

// tc_TrapCode for the frestore cases: the first trap copies the frame it
// saves to first_frame, changes it, restores it and returns to the
// instruction that trapped. The next trap goes to trap_handler. first_frame
// has the layout of a 68040 busy frame; a $30 frame is its end, from $34.
// The 12 bytes of a 68060 frame are its start. Only 68040 frames are
// changed, and FPCR is set on both:
//
//   nmexc_keep     the bits to keep in the word at $38, which has the NMNEXC
//                  and NMCEXC bits
//   shadow_mode    SHADOW_S: as the FPSP leaves an overflow for the CPU to
//                  take, FPSR and the shadow FPSR at $24 are $1048 (OVFL,
//                  with AOVFL and AINEX), and S and X are set. SHADOW_NO_S:
//                  the same with S clear. SHADOW_FRAME_ONLY and
//                  SHADOW_FPSR_ONLY: as SHADOW_NO_S, but only the longword
//                  at $24 or only FPSR is set. Busy frames only.
//   restore_fpcr   if not 0, FPCR is set to this before the frestore
void restore_handler(void);
__asm__(
    "    .text\n"
    "    .even\n"
    "    .globl _restore_handler\n"
    "_restore_handler:\n"
    "    tst.l _trap_count\n"
    "    bne _trap_handler\n"
    "    move.l (%sp),_trap_num\n"
    "    move.l (%sp)+,_first_trap_num\n"
    "    addq.l #1,_trap_count\n"
    "    fsave -(%sp)\n"
    "    tst.b _cpu_060\n"
    "    beq.s 4f\n"
    "    move.l (%sp),_first_frame\n"      // the 12 bytes of a 68060 frame
    "    move.l 4(%sp),_first_frame+4\n"
    "    move.l 8(%sp),_first_frame+8\n"
    "    jra 7f\n"
    "4:  movem.l %d0/%a0-%a2,_saved_regs\n"
    "    moveq #0,%d0\n"
    "    move.b 1(%sp),%d0\n"              // $60 busy, $30 unimplemented
    "    cmp.b #0x30,%d0\n"
    "    blo 8f\n"
    "    move.l (%sp),_first_frame\n"
    "    lea 4(%sp),%a0\n"
    "    lea _first_frame+0x64,%a1\n"
    "    sub.l %d0,%a1\n"
    "    lea -0x60(%sp,%d0.l),%a2\n"       // the field at busy frame offset X is X(a2)
    "    lsr.w #2,%d0\n"
    "    subq.w #1,%d0\n"
    "1:  move.l (%a0)+,(%a1)+\n"
    "    dbra %d0,1b\n"
    "    move.w _nmexc_keep,%d0\n"
    "    and.w %d0,0x38(%a2)\n"
    "    tst.b _shadow_mode\n"
    "    beq.s 7f\n"
    "    cmp.b #0x60,1(%sp)\n"
    "    bne.s 7f\n"
    "    cmp.b #4,_shadow_mode\n"          // SHADOW_FPSR_ONLY
    "    beq.s 3f\n"
    "    move.l #0x1048,0x24(%a2)\n"
    "3:  or.b #0x80,0x49(%a2)\n"           // X
    "    cmp.b #1,_shadow_mode\n"          // SHADOW_S
    "    bne.s 2f\n"
    "    or.b #0x01,0x48(%a2)\n"           // S
    "2:  cmp.b #3,_shadow_mode\n"          // SHADOW_FRAME_ONLY
    "    beq.s 7f\n"
    "    fmove.l #0x1048,%fpsr\n"
    "7:  tst.l _restore_fpcr\n"
    "    beq.s 8f\n"
    "    fmove.l _restore_fpcr,%fpcr\n"
    "8:  tst.b _cpu_060\n"
    "    bne.s 9f\n"
    "    movem.l _saved_regs,%d0/%a0-%a2\n"
    "9:  frestore (%sp)+\n"
    "    rte\n");

// tc_TrapCode for finding out the CPU and FPU: records the trap and resumes,
// without touching the FPU.
void detect_handler(void);
__asm__(
    "    .text\n"
    "    .even\n"
    "    .globl _detect_handler\n"
    "_detect_handler:\n"
    "    move.l (%sp)+,_trap_num\n"
    "    addq.l #1,_trap_count\n"
    "    move.l _resume_pc,2(%sp)\n"
    "    rte\n");

// Supervisor() routine: reads the PCR into pcr and sets have_pcr. Only a
// 68060 has this register. On the others the movec is an illegal
// instruction, and exec would take that as a crash in supervisor mode, so
// the routine has the illegal instruction vector to itself meanwhile, with
// interrupts off.
void read_pcr(void);
__asm__(
    "    .text\n"
    "    .even\n"
    "    .globl _read_pcr\n"
    "_read_pcr:\n"
    "    movem.l %d0-%d1/%a0-%a1,-(%sp)\n"
    "    move.w %sr,%d1\n"
    "    or.w #0x0700,%sr\n"
    "    movec %vbr,%a0\n"
    "    move.l 0x10(%a0),%a1\n"
    "    move.l #2f,0x10(%a0)\n"
    "    .word 0x4e7a,0x0808\n"            // movec pcr,d0
    "    move.l %d0,_pcr\n"
    "    move.b #1,_have_pcr\n"
    "1:  move.l %a1,0x10(%a0)\n"
    "    move.w %d1,%sr\n"
    "    movem.l (%sp)+,%d0-%d1/%a0-%a1\n"
    "    rte\n"
    "2:  move.l #1b,2(%sp)\n"             // no PCR: resume after the movec
    "    rte\n");

// Supervisor() routine for a 68060: clears the DFP bit of the PCR, which
// disables the FPU.
void enable_fpu060(void);
__asm__(
    "    .text\n"
    "    .even\n"
    "    .globl _enable_fpu060\n"
    "_enable_fpu060:\n"
    "    move.l %d0,-(%sp)\n"
    "    .word 0x4e7a,0x0808\n"            // movec pcr,d0
    "    bclr #1,%d0\n"
    "    .word 0x4e7b,0x0808\n"            // movec d0,pcr
    "    move.l (%sp)+,%d0\n"
    "    rte\n");

static const ULONG ldbl_max[3] = {0x7ffe0000, 0xffffffff, 0xffffffff};
static const ULONG ldbl_one[3] = {0x3fff0000, 0x80000000, 0x00000000};
static const ULONG ldbl_two[3] = {0x40000000, 0x80000000, 0x00000000};
static const ULONG dbl_denormal[2] = {0x00040000, 0x00000000}; // DBL_MIN / 4
static const ULONG ldbl_tiny[3] = {0x00010000, 0xffffffff, 0xffffffff};
static const ULONG ldbl_third[3] = {0x3ffd0000, 0xaaaaaaaa, 0xaaaaaaab};
// 2^-16382 and 1/4. The smallest normal extended number is 2^-16383, with an
// exponent field of 0.
static const ULONG ldbl_small[3] = {0x00010000, 0x80000000, 0x00000000};
static const ULONG ldbl_quarter[3] = {0x3ffd0000, 0x80000000, 0x00000000};

static void fpu_probe(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.l %%fpcr,%%d0\n"
                     "9:"
                     : : : "d0", "memory");
}

static void fmul_overflow(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.x (%0),%%fp0\n\t"
                     "fmove.l #0x1000,%%fpcr\n\t"
                     "fmul.x %%fp0,%%fp0\n\t"
                     "fnop\n"
                     "9:\tfmove.l #0,%%fpcr"
                     : : "a"(ldbl_max) : "fp0", "memory");
}

static void denormal_operand(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.l #2,%%fp0\n\t"
                     "fmul.d (%0),%%fp0\n\t"
                     "fnop\n"
                     "9:"
                     : : "a"(dbl_denormal) : "fp0", "memory");
}

static void fetox_unimplemented(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.l #1,%%fp0\n\t"
                     "fetox.x %%fp0\n\t"
                     "fnop\n"
                     "9:"
                     : : : "fp0", "memory");
}

// The same two cases with the first operand loaded by fmove.x: fields that
// differ from the fmove.l versions come from the load, not from the fault.
static void denormal_operand_fmovex(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.x (%1),%%fp0\n\t"
                     "fmul.d (%0),%%fp0\n\t"
                     "fnop\n"
                     "9:"
                     : : "a"(dbl_denormal), "a"(ldbl_two) : "fp0", "memory");
}

static void fetox_unimplemented_fmovex(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.x (%0),%%fp0\n\t"
                     "fetox.x %%fp0\n\t"
                     "fnop\n"
                     "9:"
                     : : "a"(ldbl_one) : "fp0", "memory");
}

// Single rounding precision, and only INEX2 enabled.
static void fmul_underflow_inexact(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.x (%0),%%fp0\n\t"
                     "fmove.x (%1),%%fp1\n\t"
                     "fmove.l #0,%%fpsr\n\t"
                     "fmove.l #0x0240,%%fpcr\n\t"
                     "fmul.x %%fp1,%%fp0\n\t"
                     "fnop\n"
                     "9:\tfmove.l #0,%%fpcr"
                     : : "a"(ldbl_tiny), "a"(ldbl_third) : "fp0", "fp1", "memory");
}

// Extended rounding precision and UNFL enabled: 2^-16382 times 1/4 is half
// the smallest normal number, so a denormal, and exact.
static void fmul_underflow_exact(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.x (%0),%%fp0\n\t"
                     "fmove.x (%1),%%fp1\n\t"
                     "fmove.l #0,%%fpsr\n\t"
                     "fmove.l #0x0800,%%fpcr\n\t"
                     "fmul.x %%fp1,%%fp0\n\t"
                     "fnop\n"
                     "9:\tfmove.l #0,%%fpcr"
                     : : "a"(ldbl_small), "a"(ldbl_quarter) : "fp0", "fp1", "memory");
}

// The same FPCR, with an overflow.
static void fmul_overflow_inexact(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.x (%0),%%fp0\n\t"
                     "fmove.l #0,%%fpsr\n\t"
                     "fmove.l #0x0240,%%fpcr\n\t"
                     "fmul.x %%fp0,%%fp0\n\t"
                     "fnop\n"
                     "9:\tfmove.l #0,%%fpcr"
                     : : "a"(ldbl_max) : "fp0", "memory");
}

// The same FPCR, with a register move that underflows or overflows when it
// rounds to single: an E1 exception, where fmul's is E3.
static void fmove_underflow_inexact(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.x (%0),%%fp1\n\t"
                     "fmove.l #0,%%fpsr\n\t"
                     "fmove.l #0x0240,%%fpcr\n\t"
                     "fmove.x %%fp1,%%fp0\n\t"
                     "fnop\n"
                     "9:\tfmove.l #0,%%fpcr"
                     : : "a"(ldbl_tiny) : "fp0", "fp1", "memory");
}

static void fmove_overflow_inexact(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "fmove.x (%0),%%fp1\n\t"
                     "fmove.l #0,%%fpsr\n\t"
                     "fmove.l #0x0240,%%fpcr\n\t"
                     "fmove.x %%fp1,%%fp0\n\t"
                     "fnop\n"
                     "9:\tfmove.l #0,%%fpcr"
                     : : "a"(ldbl_max) : "fp0", "fp1", "memory");
}

static void ftrapeq_true(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "ftst.l #0\n\t"
                     "ftrapeq\n\t"
                     "fnop\n"
                     "9:"
                     : : : "memory");
}

static void divu64(void)
{
    __asm__ volatile("move.l #9f,_resume_pc\n\t"
                     "moveq #0,%%d0\n\t"
                     "moveq #1,%%d1\n\t"
                     "moveq #3,%%d2\n\t"
                     "divu.l %%d2,%%d1:%%d0\n"
                     "9:"
                     : : : "d0", "d1", "d2", "memory");
}

// Instructions to run before a case, with registers and operands that the
// cases do not use. They raise no exceptions.
static void prelude_none(void)
{
}

static void prelude_fadd(void)
{
    __asm__ volatile("fmove.l #5,%%fp1\n\t"
                     "fmove.l #9,%%fp2\n\t"
                     "fadd.x %%fp1,%%fp2\n\t"
                     "fnop"
                     : : : "fp1", "fp2");
}

static void prelude_fdiv(void)
{
    __asm__ volatile("fmove.l #6,%%fp3\n\t"
                     "fmove.l #96,%%fp4\n\t"
                     "fdiv.x %%fp3,%%fp4\n\t"
                     "fnop"
                     : : : "fp3", "fp4");
}

// Runs test under the detect handler and returns the trap it took, or 0.
static ULONG detect(struct Task *me, void (*test)(void))
{
    trap_num = trap_count = 0;
    me->tc_TrapCode = (APTR) detect_handler;
    test();
    return trap_count ? trap_num : 0;
}

static void run_with_handler(struct Task *me, const char *name, void (*test)(void),
                             const char *after, void (*prelude)(void), void (*handler)(void))
{
    trap_num = trap_count = fsave_size = 0;
    fsave_frame[0] = 0;
    for (int i = 0; i < 4; i++) {
        exc_frame[i] = 0;
    }
    PRINT("%s%s...\n", (ULONG) name, (ULONG) after);
    Flush(Output());

    me->tc_TrapCode = (APTR) handler;
    prelude();
    test();

    PRINT("%s%s: trap %lu, %lu time(s)\n", (ULONG) name, (ULONG) after, trap_num, trap_count);
    if (trap_count != 0) {
        PRINT("  exception frame: SR $%04lx PC $%08lx format/vector $%04lx, then $%08lx $%04lx\n",
              exc_frame[0] >> 16, (exc_frame[0] << 16) | (exc_frame[1] >> 16),
              exc_frame[1] & 0xffff, exc_frame[2], exc_frame[3] >> 16);
        PRINT("  fsave $%08lx\n", fsave_frame[0]);
        for (ULONG i = 1; i <= fsave_size / 4; i++) {
            PRINT(i % 8 == 1 ? "  frame: $%08lx" : " $%08lx", fsave_frame[i]);
            if (i % 8 == 0 || i == fsave_size / 4) {
                PRINT("\n");
            }
        }
    }
    Flush(Output());
}

static void run(struct Task *me, const char *name, void (*test)(void),
                const char *after, void (*prelude)(void))
{
    run_with_handler(me, name, test, after, prelude, trap_handler);
}

static void run_restored(struct Task *me, const char *name, void (*test)(void), const char *how,
                         UWORD keep, UBYTE shadow, ULONG fpcr)
{
    nmexc_keep = keep;
    shadow_mode = shadow;
    restore_fpcr = fpcr;
    first_trap_num = 0;
    for (int i = 0; i < 25; i++) {
        first_frame[i] = 0;
    }
    run_with_handler(me, name, test, how, prelude_none, restore_handler);
    if (trap_count < 2) {
        PRINT("  no trap after the frame was restored\n");
    }
    if (cpu_060) {
        PRINT("  the first trap was %lu, fsave $%08lx\n", first_trap_num, first_frame[0]);
        PRINT("  first: $%08lx $%08lx\n", first_frame[1], first_frame[2]);
        Flush(Output());
        return;
    }
    PRINT("  the first trap was %lu, fsave $%08lx, $38: $%04lx, $48: $%08lx\n", first_trap_num,
          first_frame[0], first_frame[0x38 / 4] >> 16, first_frame[0x48 / 4]);
    for (ULONG i = 1; i < 25; i++) {
        PRINT(i % 8 == 1 ? "  first: $%08lx" : " $%08lx", first_frame[i]);
        if (i % 8 == 0) {
            PRINT("\n");
        }
    }
    Flush(Output());
}

static void run_restored_both(struct Task *me, const char *name, void (*test)(void))
{
    run_restored(me, name, test, ", frame restored with NMCEXC cleared", 0, SHADOW_NONE, 0);
    run_restored(me, name, test, ", frame restored unchanged", 0xffff, SHADOW_NONE, 0);
}

// An E1 frame has two NMCEXC bits for an overflow or an underflow: clear one
// of the two at a time.
static void run_restored_e1_bits(struct Task *me, const char *name, void (*test)(void))
{
    run_restored(me, name, test, ", frame restored with NMCEXC $60 cleared", 0xff9f, SHADOW_NONE, 0);
    run_restored(me, name, test, ", frame restored with NMCEXC $03 cleared", 0xfffc, SHADOW_NONE, 0);
}

static void run_with_preludes(struct Task *me, const char *name, void (*test)(void))
{
    run(me, name, test, "", prelude_none);
    run(me, name, test, ", after fadd", prelude_fadd);
    run(me, name, test, ", after fdiv", prelude_fdiv);
}

int entry(void)
{
    SysBase = *(struct ExecBase **) 4;
    DOSBase = (struct DosLibrary *) OpenLibrary((CONST_STRPTR) "dos.library", 36);
    if (DOSBase == nullptr) {
        return RETURN_FAIL;
    }

    UWORD attn = SysBase->AttnFlags;
    int rc = RETURN_OK;

    PRINT("%s\n", (ULONG) (version + 6));
    PRINT("AttnFlags $%04lx\n", (ULONG) attn);
    Flush(Output());
    if (!(attn & AFF_68020)) {
        PRINT("needs a 68020 or later\n");
        rc = RETURN_WARN;
    } else {
        struct Task *me = FindTask(nullptr);
        APTR old_trap = me->tc_TrapCode;

        have_pcr = 0;
        Supervisor((APTR) read_pcr);
        cpu_060 = have_pcr;
        if (cpu_060) {
            // $0430 in the upper word is a 68060, $0431 a 68LC060 or
            // 68EC060; then the revision, and DFP in bit 1.
            PRINT("68060: yes, PCR $%08lx: %s, revision %lu, FPU %s\n", pcr,
                  (ULONG) ((pcr >> 16) == 0x0430 ? "68060" : "68LC060 or 68EC060"),
                  (pcr >> 8) & 0xff, (ULONG) (pcr & 2 ? "disabled" : "enabled"));
        } else {
            PRINT("68060: no\n");
        }

        ULONG fpu_trap = detect(me, fpu_probe);

        if (fpu_trap != 0 && cpu_060 && (pcr & 2)) {
            // Without SetPatch, exec saves no FPU context, so the FPU can be
            // turned on for this task alone.
            Supervisor((APTR) enable_fpu060);
            PRINT("FPU turned on in the PCR\n");
            fpu_trap = detect(me, fpu_probe);
        }
        Flush(Output());
        if (fpu_trap != 0) {
            PRINT("no FPU: fmove from FPCR took trap %lu\n", fpu_trap);
            rc = RETURN_WARN;
        } else {
            run_with_preludes(me, "fmul overflow with OVFL enabled", fmul_overflow);
            run_with_preludes(me, "denormal operand", denormal_operand);
            run_with_preludes(me, "fetox", fetox_unimplemented);
            run_with_preludes(me, "denormal operand, fmove.x load", denormal_operand_fmovex);
            run_with_preludes(me, "fetox, fmove.x load", fetox_unimplemented_fmovex);
            run(me, "ftrapeq, condition true", ftrapeq_true, "", prelude_none);
            run(me, "64-bit divu.l", divu64, "", prelude_none);
            run_restored_both(me, "fmul underflow with INEX2 enabled", fmul_underflow_inexact);
            run_restored_both(me, "fmul overflow with INEX2 enabled", fmul_overflow_inexact);
            run_restored_both(me, "fmove underflow with INEX2 enabled", fmove_underflow_inexact);
            run_restored_both(me, "fmove overflow with INEX2 enabled", fmove_overflow_inexact);
            run_restored_e1_bits(me, "fmove underflow with INEX2 enabled", fmove_underflow_inexact);
            run_restored_e1_bits(me, "fmove overflow with INEX2 enabled", fmove_overflow_inexact);

            const char *inexact = "fmul underflow with INEX2 enabled";
            run_restored(me, inexact, fmul_underflow_inexact,
                         ", frame restored with OVFL in the shadow FPSR, S set, NMCEXC cleared",
                         0, SHADOW_S, 0);
            run_restored(me, inexact, fmul_underflow_inexact,
                         ", frame restored with OVFL in the shadow FPSR, S clear, NMCEXC cleared",
                         0, SHADOW_NO_S, 0);

            // Which of the two the next frame takes its longword at $24 from.
            run_restored(me, inexact, fmul_underflow_inexact,
                         ", frame restored with OVFL at $24 only, S clear, NMCEXC cleared",
                         0, SHADOW_FRAME_ONLY, 0);
            run_restored(me, inexact, fmul_underflow_inexact,
                         ", frame restored with OVFL in FPSR only, S clear, NMCEXC cleared",
                         0, SHADOW_FPSR_ONLY, 0);

            // The shadow FPSR cases with a frame whose own result is exact, so that
            // an inexact trap can only come from the overflow in the shadow FPSR.
            // The handler enables INEX2 alone before the frestore.
            const char *exact = "exact fmul underflow with UNFL enabled";
            run_restored(me, exact, fmul_underflow_exact,
                         ", frame restored unchanged, FPCR $0200", 0xffff, SHADOW_NONE, 0x0200);
            run_restored(me, exact, fmul_underflow_exact,
                         ", frame restored with NMCEXC cleared, FPCR $0200", 0, SHADOW_NONE, 0x0200);
            run_restored(me, exact, fmul_underflow_exact,
                         ", frame restored with OVFL in the shadow FPSR, S set, NMCEXC cleared, FPCR $0200",
                         0, SHADOW_S, 0x0200);
            run_restored(me, exact, fmul_underflow_exact,
                         ", frame restored with OVFL in the shadow FPSR, S clear, NMCEXC cleared, FPCR $0200",
                         0, SHADOW_NO_S, 0x0200);
        }
        me->tc_TrapCode = old_trap;
    }

    CloseLibrary((struct Library *) DOSBase);
    return rc;
}
