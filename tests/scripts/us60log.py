#!/usr/bin/env python3
"""US60's log (tests/apps/us60.c) reduced to what the boot-test case
userhotkey compares with Windows 3.1's: WM_SETHOTKEY's answers and, per
step, what a hot key's press does.

usage: us60log.py LOG

Left out, because it is not the hot keys' and w16's USER has it otherwise
(ARCHITECTURE.md 10.8):
- what a step does before its "== name" line in the key steps (SetFocus and
  the like bring the windows into place), and steps 14, 15 (the first of
  two windows with a key hidden: w16 differs on purpose, the case looks at
  that itself; B made an icon), 43 (SwitchToThisWindow with FALSE of an
  icon: 3.1 leaves the old window above its own task's others) and 23 and
  52 (a message box ends); of 50 only what WH_SHELL is told;
- WM_WINDOWPOSCHANGING and -CHANGED but the first of a window in a step,
  their hwndInsertAfter and flags; all of them as a menu comes up;
- WM_SETFOCUS and WM_KILLFOCUS that name the window itself;
- bit 29 of Alt's own release, played from the journal; keys as WM_SYSKEY...
  or WM_KEY... with a system-modal window (31) and in a disabled one (36);
- the capture while a menu is up (w16's menus take none), icon titles.
"""
import re
import sys

step, body, seen = -1, False, set()
for line in open(sys.argv[1], encoding='latin-1'):
    line = line.rstrip()
    m = re.match(r'step (\d+)$', line)
    if m:
        step, seen = int(m[1]), set()
        body = step == 0 or 37 <= step <= 43
        print(line)
        continue
    body = body or line.startswith('== ')
    if step < 0 or not body or step in (14, 15, 23, 43, 52) or line.startswith('A US60X '):
        continue
    if step == 50 and re.match(r'state|[AB] ', line):
        continue
    if re.match(r'. (\S+) (KILL|SET)FOCUS \1$', line):
        continue
    if ' POSCHANG' in line:
        if step in (27, 44, 46, 53):
            continue
        line = re.sub(r' after=.*', '', line)
        if line in seen:
            continue
        seen.add(line)
    line = re.sub(r'(SYSKEYUP 0012 0001) E038', r'\1 C038', line)
    if step in (31, 36):
        line = line.replace(' SYSKEY', ' KEY')
    if line.startswith('state'):
        line = line.replace(' #32772', '')
        if '#32768' in line:
            line = re.sub(r' cap=\S+', '', line)
    print(line)
