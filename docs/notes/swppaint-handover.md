# SetWindowPos's painting (US47, boot-test case swppaint): handover

State of branch at handover: USER paints frames and backgrounds within
SetWindowPos as 3.1 does (ARCHITECTURE.md 10.4, US47; `user/pos.c`
swp_paint, `user/paint.c` add_update and sync_paint, `user/defwnd.c`
WM_NCPAINT's WM_GETTEXT and WM_SYNCPAINT, `user/mdi.c` the icon title).
`mdidestroy` compares the painting messages again (case icon left out,
`US47SKIP=icon`); `swppaint` compares US47's log with 3.1's, the cases
not alike yet left out (`US47SKIP` in tests/boottest.sh).

## Tests run (installation-05, run name w16-swppaint)

- make test: pass.
- ok: swppaint, mdidestroy@user, destroytree, nccalc, mdimax, mdistyle,
  user, userk, alttab (5 parts), w16groups, pmarrange, winfile,
  w16winfile, gdi, tree, treek386, write, cplclick (8 parts), control,
  icons, combo.
- FAIL: mdidestroy@tree (w16's USER and GDI): US46 stops in case max.
  Found: with the copy of the bits kept (swp_paint's BitBlt, screen to
  screen) turned off the part passes, so the copy stops in w16's GDI or
  display driver. Through USER's own screen DC with SelectClipRgn it
  stopped cplclick co-tree too; through a cache DC of the desktop
  (get_dc with the kept region as its visible region) cplclick passes
  and mdidestroy@tree still stops. Suspect: an overlapping screen to
  screen BitBlt over a clip region of several rectangles (gdi/blt.c
  blt_out goes through the rectangles top to bottom whatever the
  direction of the copy, and hands each to the driver). That is GDI,
  where another agent works on the BitBlt / GetDIBits hang: hand it over
  rather than work around it in USER.
- Not run yet: the full boot test against master.

## Not alike yet (US47SKIP)

ShowWindow's minimise / restore / maximise of a top-level window (3.1:
one SetWindowPos with the Z order and the activation inside it, flags
0170h / 0120h / 0020h, the icon title made after), SW_HIDE (3.1 brings
nothing up when it activates the next window), DestroyWindow of the
active window (3.1 activates the next before WM_DESTROY), SWP_NOCOPYBITS
moves (3.1's regions complex), EndDeferWindowPos's one region for all its
windows, HWND_BOTTOM given as 1 in WINDOWPOS (w16 gives the last window;
US43's Alt+Esc rule may come from switch.c's explicit window: check
before changing), CS_SAVEBITS window creation (lParam per run). US46's
case icon: 3.1 repaints the icon's title within the deferred move.

A probe of WM_SYNCPAINT across two tasks is still to be written (the
rule is from Schulman's SNOOP trace). Whether a caption shows what
WM_GETTEXT answers is open: a probe case for it stopped on 3.1 before
its first window (removed).
