# m68k-fpu-probes

Small AmigaOS programs that show what the FPU of a 68040 or 68060 does when
it raises an exception: which trap is taken, and what the FSAVE frame holds.
They print what they find; nothing passes or fails. They were written to
check emulators against real hardware.

| program | run it | what it shows |
|---|---|---|
| `rawframe` | booted without SetPatch, so with no 68040.library or 68060.library | the exception frame and the FSAVE frame of each kind of FPU trap, and which exception FRESTORE makes pending again after a handler has changed the frame |
| `fpsptest` | after SetPatch, with the CPU library loaded | that unimplemented instructions, denormal operands and the 64-bit multiply give the right results, and that an enabled overflow reaches the task's trap handler once |

`rawframe` also runs on a 68020 or 68030 with a 68881 or 68882, where most
cases do not trap.

## Building

With the [m68k-amigaos-gcc](https://github.com/AmigaPorts/m68k-amigaos-gcc)
cross compiler:

    make CC=/path/to/bin/m68k-amigaos-gcc

The [releases](https://github.com/codewiz/m68k-fpu-probes/releases) have the
programs built, in an LHA archive. `make release` packs the same archive.

## Running

The first line of the output is the program's version: the release it was
built from, or the commit for a build in between. Send it along with the
rest: the cases change between versions.

`rawframe` must run before anything installs trap handlers for the FPU. Boot
with no startup-sequence (hold both mouse buttons at reset for the boot
menu), then:

    rawframe >RAM:rawframe.txt

Without SetPatch, exec may not know that the CPU is a 68060, and the ROM of
the CPU card may have left its FPU disabled. The program finds out by reading
the PCR, which only a 68060 has, prints it, and enables the FPU for the run.

`fpsptest` runs from a normal boot:

    fpsptest >RAM:fpsptest.txt
    fpsptest CLEAR >RAM:fpsptest-clear.txt

With `CLEAR`, its trap handler clears the pending exception before it
returns, as a program's own handler has to.

## Reading a 68040 frame

Offsets are from the start of a busy frame, as the program prints them: the
`fsave` longword first, then eight longwords per `frame:` line starting at
`$04`. A `$30` frame is the end of a busy frame, from `$34`.

| offset | field |
|---|---|
| `$00` | version and size: `$4160` busy, `$4130` unimplemented instruction or E1 exception, `$4100` idle |
| `$24` | the FPSP's shadow FPSR. The CPU puts bits 23-16 of the faulting instruction's address in the upper word and its bits 2-1 in the lower; the other bits of the lower word are those of the frame restored last |
| `$38` | the NMNEXC and NMCEXC bytes, in the upper word |
| `$48` | flags: E1 is bit 26, E3 bit 25, S bit 24 |

## What a 68040 does

From `rawframe 3.1` on an A4000 with a 68040 and no CPU library; the whole
output is in [results/codewiz-040-rawframe3.1.txt](results/codewiz-040-rawframe3.1.txt).
FPCR enables only INEX2. The handler of the first trap saves the frame, restores
it changed or unchanged, and returns to the same instruction.

| first trap | frame | `$38` | second trap, frame unchanged | second trap, `$38` cleared |
|---|---|---|---|---|
| `fmul` underflow | E3, `$60` | `$0020` | 51 | 49 |
| `fmul` overflow | E3, `$60` | `$0040` | 53 | 49 |
| `fmove` to a register, underflow | E1, `$30` | `$0021` | 51 | 49 |
| `fmove` to a register, overflow | E1, `$30` | `$0042` | 53 | 49 |

- FRESTORE makes a disabled overflow or underflow pending again from bits
  `$40` and `$20` of `$38`. The bits `$02` and `$01` of an E1 frame do not
  count.
- With those bits cleared, the CPU takes the inexact trap, also when the
  result is exact, and also with an overflow in the shadow FPSR, with S set
  or clear.
- `$1048` written to `$24` of the restored frame is in the frame of the next
  trap, with the address bits. Written to FPSR alone, it is not
  (`rawframe 3.2` on two more 68040s).

These measurements are behind BlitterStudio/amiberry#2930 and
BlitterStudio/amiberry#2960.

## What a 68060 does

From `rawframe 3.2` and `3.3` on 68060s of revision 1 and 6 with no CPU
library.

- A state frame is 12 bytes: the exponent of the operand, a format word and
  its mantissa. The format word is `$6000` for an idle frame and `$E000` for
  an exception frame, with the exception in the low bits: 3 underflow,
  5 overflow, 7 unsupported operand.
- `fetox` and `ftrapeq` take vector 11, and the 64-bit `divu.l` vector 61.
  On some machines exec hands vector 61 to the task as trap 4.
- FRESTORE of an exception frame makes the same exception pending again,
  also when FPCR no longer enables it.
- After the `ftrapeq` trap, FSAVE gives an idle frame on revision 6 and a
  null frame on the one revision 1 measured.
- AttnFlags is `$000F`: exec reports neither the 68060 nor its FPU. On some
  machines the FPU is disabled in the PCR until a CPU library loads;
  `rawframe 3.2` stops there, and `3.3` enables it.

## Results

The files in `results/` are named `<who>-<cpu>-rawframe<version>.txt`; the
CPU is `040`, or `060r1` and `060r6` for a 68060 of revision 1 and 6. All
ran without a CPU library, except the one marked `setpatch`.

| file | notes |
|---|---|
| `codewiz-040-rawframe3.1.txt` | A4000 |
| `cdh-040-rawframe3.2.txt` | |
| `cdh-060r6-rawframe3.2.txt` | |
| `kavanoz-040-rawframe3.2.txt` | |
| `kavanoz-060r1-rawframe3.2.txt` | stops at the FPU check |
| `kavanoz-060r1-rawframe3.2-setpatch.txt` | after a normal boot, with the CPU library loaded |
| `kavanoz-060r6-rawframe3.2.txt` | |
| `wrangler-060r1-rawframe3.2.txt` | stops at the FPU check |
| `wrangler-060r1-rawframe3.3.txt` | |
| `wrangler-060r6-rawframe3.2.txt` | CyberStorm PPC; stops at the FPU check |
| `wrangler-060r6-rawframe3.3.txt` | CyberStorm PPC |

## License

0BSD, see [LICENSE](LICENSE).
