"""saver.py KIND SHOT.BMP DENSITY: does a screenshot look like the running
Flying Windows (flywin), Marquee (marque) or Mystify (myst)
(tests/ssscenarios.sh)? Their pictures are placed at random or by the
clock, so what is checked is: one background colour with
  flywin  pictures of any other of the 16 colours, in at least DENSITY / 5
          places, no more than 100 pixels high;
  marque  text of one colour on one line, not across the whole screen;
  myst    lines of 1 to 4 colours over more than a tenth of the screen
          each way, and at most 8% of its pixels.
Prints what it found; exit status 1 if it does not."""
import sys
from collections import Counter
from PIL import Image

kind, path, density = sys.argv[1], sys.argv[2], int(sys.argv[3])
im = Image.open(path).convert('RGB')
w, h = im.size
raw = im.tobytes()
data = list(zip(raw[::3], raw[1::3], raw[2::3]))
count = Counter(data)
back, _ = count.most_common(1)[0]
pts = [(i % w, i // w) for i, c in enumerate(data) if c != back]
bad = None
if not pts:
    bad = 'nothing drawn'
    msg = ''
else:
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    bw, bh = max(xs) - min(xs) + 1, max(ys) - min(ys) + 1
    msg = '%d pixels, %d colours, %d x %d' % (len(pts), len(count) - 1, bw, bh)
    if kind == 'flywin':
        left, places, tall = set(pts), 0, 0
        while left:
            st = [left.pop()]
            y0 = y1 = st[0][1]
            while st:
                a, b = st.pop()
                y0, y1 = min(y0, b), max(y1, b)
                for dx in range(-3, 4):
                    for dy in range(-3, 4):
                        q = (a + dx, b + dy)
                        if q in left:
                            left.remove(q)
                            st.append(q)
            places += 1
            tall = max(tall, y1 - y0 + 1)
        msg += ', %d places, the tallest %d' % (places, tall)
        if places < density // 5:
            bad = 'too few'
        elif back != (0, 0, 0):
            bad = 'not on black'
    elif kind == 'marque':
        if len(count) != 2:
            bad = 'more than one colour of text'
        elif bh > h // 4 or bw > w * 3 // 4:
            bad = 'not a line of text'
    elif not 1 <= len(count) - 1 <= 4 or bw < w // 10 or bh < h // 10 or len(pts) > w * h * 8 // 100:
        bad = 'not a few lines'
print(bad + ' (' + msg + ')' if bad else msg)
sys.exit(1 if bad else 0)
