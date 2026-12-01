# Calculator outside audit: triage

An outside correctness and 80286 performance audit of `shell/calc/`
(CALC.EXE) made 12 findings. Each was checked against the code and
against Windows 3.1's CALC.EXE black-box (CA1, `tests/apps/ca1.c`, and SNAP
on the reference install, in DOSBox-X with a coprocessor and without one
(`REFRUN_FPU=false`), on an emulated 386 and 80286). The CA1 lines are
`tests/scripts/calcca/audit.txt` (run by `tests/calcscenarios.sh`); the
timings are CAPERF's (`tests/apps/caperf.c`, an emulated 80286 at a fixed
2000 cycles a millisecond).

Verdicts: REAL, FALSE, 3.1-BEHAVIOUR (kept), HARDENING, PARTLY, UNSURE;
performance WORTHWHILE or NOT-WORTHWHILE.

## High

**H1 asinh/acosh overflow; FSQRT of +Inf or NaN raising 88h without a
coprocessor — PARTLY.**
- "Result is too large to store." for asinh and acosh from 1.341e154 on
  (x*x overflows a double) is what 3.1 shows too (`1.34x154ihs` is
  355.5839211156, `1.341x154ihs` too large, with and without a
  coprocessor): 3.1-BEHAVIOUR, kept.
- The 88h hazard is FALSE in effect: Calculator never sets a handler
  (`__fpMath` 3), and WIN87EM calls none then (w16's `call_handler` skips
  a null one; Microsoft's showed the same results in every case). Not
  passing an infinity or NaN to FSQRT any more is kept as hardening.
- Statistics `s` with a NaN variance (1e200 twice): 3.1 shows too large,
  as w16 did; now without FSQRT.
- Found next to it, REAL: asinh of a negative number. 3.1 computes
  ln(x + sqrt(x*x+1)) as it stands: -1e5 gives -12.20607376219 (w16 had
  the exact -12.20607264556), -1e8 to -1.3e154 "Result of function is
  undefined." (the sum cancels to 0), from -1.341e154 on "Invalid value
  for this function."; w16 gave the exact values and "too large". Fixed.
- Also found, REAL, without a coprocessor only: 2^100000 (and e^x, 10^x
  that far out) came out as 2 under WIN87EM's emulator, whose FSCALE uses
  only 16 bits of the scale (ARCHITECTURE.md 9.2); 3.1 shows too large.
  The exponent is now taken as +-2048 beyond that before FSCALE.

**H2 MAXOPS 8 against "3.1's 25" — REAL (the 25 is FALSE).** 3.1 keeps
every pending operator: `1+2*3*...*10=` is 3628801 (w16 3628810),
`1+2*2*...` with 60 and 408 operators was exact, and a chain of 1311
never collapsed. No fixed depth is observable, so there is none now: one
stack for all parenthesis levels, grown as needed (an allocation failure
evaluates early instead). Found with it, REAL: 3.1 evaluates the pending
operators at the end whose precedence is not below the new one's even
when it does not show the result (`2+3*4*` shows 4, but x^3 then is 1728,
`2+3*4*r` 0.08333333333333, `1+8y3*i2=` 1025 with the power done before
Inv, and `6+4/0*` is an error at the `*`); w16 left them pending. Fixed.
The 25 of Microsoft's later engine (MAXPRECDEPTH) does not apply.

**H3 FSTCW without FWAIT before the CPU reads cw_save — FALSE.** Intel's
80286 manual (Programming Numeric Applications, data synchronization):
FSTSW/FNSTSW, FSTCW/FNSTCW, FLDCW, FRSTOR and FLDENV "are all guaranteed
to finish their execution before the CPU can read or alter the referenced
memory locations" (the 80287 requests the data channel before the CPU's
next instruction); the 387 is synchronous for these too. Under WIN87EM's
emulator the instruction is an interrupt that completes before returning.
No change.

## Medium

**M1 no int_result in rparen and calc_load — REAL.** 3.1:
`(FFFFFFFF+1)` in hex is too large (w16 0), `(1/2)*2=` 0, `(7/2)*2=` 6
(w16 1 and 7), octal and binary alike; 1.5 LOADed from the Statistics
Box in hex, then `*2=`, is 2 (w16 3). Fixed.

**M2 binop pushes +-Inf after show_x sets the error — PARTLY.** The
mechanism is real (CE then `5=` gave "too large" again) but the proposed
`return` is not 3.1's behaviour either. 3.1: an operation that fails
inside an evaluation shows its error, counts as 0, the rest is evaluated,
and the operator is kept: CE then `5=` after `1x307*1000*` is 0, after
`1x307*1000+` 5, `1x307+1x307*1000-` CE 5 `=` 1.e+307, `5+4/0-` CE 3 `=`
2, `1x307*1000=` CE 5 `=` 0 (the repeated operation on the 0),
`2*(1x307*1000)` CE 5 `=` 10. A too large x^y counts as the largest
double (`2y1x5+` CE 5*0= shows 1.797693134862e+308). Fixed. Left: `2y1x5+`
CE 5 `=` is too large in 3.1 and 1.797693134862e+308 here (with Copy
refused in 3.1: an error state that shows a number; not understood).

**M3 start_entry does not clear xfixed — REAL.** 3.1: `1x20=` +/- CE `.5`
is 0.5 and Copy after the point gives "0."; w16 ignored the point (5).
Fixed.

**M4 Statistics Box and its thunk left on exit — HARDENING.** With the
box open, closing Calculator leaves the same screen on 3.1 and w16 (USER
destroys a task's windows; SNAP, 0 pixels differ), and the thunk goes
with the task. Cheap, so done: WM_DESTROY destroys the box, frees the
thunk and the cached pens.

## Low

**WM_CANCELMODE — REAL, differently.** 3.1 has no held state to cancel: a
key acts when the button goes *down* on it (the display shows the digit
while the button is held; moving off and releasing elsewhere changes
nothing; WM_CANCELMODE while held changes nothing either), and the key is
not shown inverted while held. w16 inverted the key, captured the mouse
and acted on the button-up over the same key, so WM_CANCELMODE (which
releases the capture) could leave a key inverted. Now a key acts on
button-down with only a flash (UNVERIFIED: the flash itself, too short
for screenshots); no capture.

**ui_stat_add stores before LB_ADDSTRING's failure is checked —
HARDENING.** Fixed; the fixed 512-value array is gone too (no arbitrary
limit; values grow with memory, as the list box does: 3.1 took 600, and
so does w16 now, where it stopped at 512). Seen with it, not changed: s of
600 ones is 0.0000000004305183862574 in 3.1 and invalid here (exactly 0
variance); 3.1's way of summing is not known.

## 80286 performance

Measured with CAPERF without a coprocessor (with one in brackets), ms:

| | before | after | 3.1 |
|---|---|---|---|
| full repaint, scientific view | 601 [601] | 516 [516] | 1208 |
| one key's repaint | 282 [282] | 20 [20] | 432 |
| C 1 = 1/x 1/x | 176 [159] | 41 [25] | 69 [44] |
| C 1 Exp 300 = 1/x 1/x | 626 [365] | 143 [82] | 143 [80] |

**draw_paint: 58 pens, 58 LoadStrings, no rcPaint culling — WORTHWHILE.**
Labels, their extents and the four coloured pens are made once; keys
outside the update box are skipped. One key's repaint 14 times faster,
a full one 14%. The screens are pixel-identical (calcscenarios screens).

**Linear 10^n loops — WORTHWHILE, but not by squaring.** Squaring
changes 10^n's last bits for n > 27 and with them displayed digits; every
32nd power of the same multiplication chain is kept instead, so at most
31 multiplications remain and the values are bit-identical. With the
64-bit-to-decimal conversion done by DIV by 10000 (it called the long
division helper twice per word per digit), entry and display of 1e300
and 1e-300 went from 626 to 143 ms, numbers near 1 from 176 to 41 ms.

**Redundant USER calls in ui_update, on_command, StatDlgProc —
WORTHWHILE in part.** ui_update set every indicator and check box on each
key (each a repaint); now only what changed (part of the 176 -> 41 ms).
on_command's second update_radios is gone. StatDlgProc's GetDlgItem per
message: NOT-WORTHWHILE (one call, no repaint).

## Also seen, not changed

- More than 25 nested parentheses: 28 opened and 25 closed then `=` gave
  226440575 in 3.1, 1480553855 here (w16 ignores parentheses past 25);
  3.1's rule not found.
- Exp then a minus: `1x-2=`, `1x-200*3=` and `3*1x-2=` agree, but
  `1x-200*1x200=` is too large in 3.1 (here -2.e+202); not understood.
- Without a coprocessor 3.1's own results differ from its results with
  one in the last digits of sin, cos, tan, e^x and of `1.0000000000005*1`
  (behaviour, exponent-digits, mixed: 34 lines); w16's results there are
  the same before and after this work (WIN87EM's last bits, allowed).

The differences left are listed in `tests/scripts/calcca.known` (audit).

## Commit

Every fix above is in one commit, "Calculator: the outside audit's
findings (pending operators, errors in an evaluation, asinh, hex
parentheses, mouse, 80286 speed)", with this note, the CA1 lines
(`tests/scripts/calcca/audit.txt`), their known differences and CAPERF.
Tests: `make test`; `tests/calcscenarios.sh` (screens 0 pixels, results
all differences known, help) with a coprocessor and its results without
one; the audit lines with and without a coprocessor on a 386 and an
80286 and with w16's WIN87EM; the boot test.
