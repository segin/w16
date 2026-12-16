import sys
# iniset.py FILE SECTION:KEY=VALUE ...: set keys in a CRLF .INI file (tests)
# SECTION:+KEY=VALUE adds the line at the section's end even when the key
# is there already (e.g. one more [386Enh] device=); SECTION:-KEY= removes
# the key's lines (SECTION:-KEY=VALUE only the line with that value)
path = sys.argv[1]
for spec in sys.argv[2:]:
    sec, kv = spec.split(':', 1)
    if kv.startswith('-'):
        key = kv[1:].split('=', 1)[0].strip().lower()
        # (SECTION:-KEY=VALUE: only the line with that value)
        want = kv.split('=', 1)[1].strip().lower() if '=' in kv else ''
        lines = open(path, 'rb').read().decode('latin-1').split('\r\n')
        out, cur = [], None
        for l in lines:
            s = l.strip()
            if s.startswith('['):
                cur = s[1:s.find(']')].lower()
            elif cur == sec.lower() and '=' in s and s.split('=')[0].strip().lower() == key \
                    and (not want or s.split('=', 1)[1].strip().lower() == want):
                continue
            out.append(l)
        open(path, 'wb').write('\r\n'.join(out).encode('latin-1'))
        continue
    key, val = kv.split('=', 1)
    if key.startswith('+'):
        key = key[1:]
        lines = open(path, 'rb').read().decode('latin-1').split('\r\n')
        out, cur, done = [], None, False
        for l in lines:
            s = l.strip()
            if s.startswith('['):
                if cur == sec.lower() and not done:
                    while out and out[-1] == '':
                        out.pop()
                    out += [f'{key}={val}', '']
                    done = True
                cur = s[1:s.find(']')].lower()
            out.append(l)
        if not done:
            if cur != sec.lower():
                out.append(f'[{sec}]')
            out.append(f'{key}={val}')
        open(path, 'wb').write('\r\n'.join(out).encode('latin-1'))
        continue
    lines = open(path, 'rb').read().decode('latin-1').split('\r\n')
    out, cur, done = [], None, False
    for l in lines:
        s = l.strip()
        if s.startswith('['):
            if cur == sec.lower() and not done:
                out.append(f'{key}={val}'); done = True
            cur = s[1:s.find(']')].lower()
        elif cur == sec.lower() and '=' in s and s.split('=')[0].strip().lower() == key.lower():
            if not done:
                out.append(f'{key}={val}'); done = True
            continue
        out.append(l)
    if not done and cur == sec.lower():
        while out and out[-1] == '':
            out.pop()
        out.append(f'{key}={val}')
    elif not done:
        out += [f'[{sec}]', f'{key}={val}']
    open(path, 'wb').write('\r\n'.join(out).encode('latin-1'))
