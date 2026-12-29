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

Without SetPatch, exec may not know that the CPU is a 68060. The program
finds out by itself in most cases; if the ROM of the CPU card emulates the
64-bit divide, say so with `rawframe 060`.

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
| `$24` | shadow FPSR |
| `$38` | the NMNEXC and NMCEXC bytes, in the upper word |
| `$48` | flags: E1 is bit 26, E3 bit 25, S bit 24 |

## What a 68040 does

From `rawframe 3.1` on an A4000 with a 68040 and no CPU library; the whole
output is in [results/a4000-68040/rawframe-3.1.txt](results/a4000-68040/rawframe-3.1.txt).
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

These measurements are behind BlitterStudio/amiberry#2930 and
BlitterStudio/amiberry#2960.

## License

0BSD, see [LICENSE](LICENSE).
