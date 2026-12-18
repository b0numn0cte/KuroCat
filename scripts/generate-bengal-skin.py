#!/usr/bin/env python3
"""Generates skins/bengal.kurocat: a Bengal cat as an ordinary `.kurocat` skin.

The Bengal's coat is data only (docs/skin-format.md): a golden-tan body with a lighter chest, two-tone
rosettes and spots on the body, the tabby mask and forehead "M" on the head, barred legs, a ringed tail
with a dark tip, and small rounded ears with dark rims. Nothing here needs a change to the renderers, so
the skin works in every KuroCat from 1.4.4 on.

    python scripts/generate-bengal-skin.py          # writes skins/bengal.kurocat
    python scripts/generate-bengal-skin.py --check  # fails when the file is stale

Look at the result with tests/win-render/render_skin.cpp (Windows) or tests/linux-render/render_poses.cpp.
"""
import argparse
import json
import math
import random
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'skins' / 'bengal.kurocat'

GOLD = '#D8A055'        # the background colour of the coat
GOLD_DARK = '#C58C47'   # the same, lower on the body and on the ears
CREAM = '#EDDBB4'       # muzzle, chin, around the eyes
BELLY = '#E9CC92'       # the lighter chest and belly: a soft cream-gold, a step from the body
DARK = '#2B1F1A'        # the outline of every marking: the darkest brown
CENTRE = '#8E4B23'      # the warm centre of a rosette
IRIS = '#B4C63C'        # green-gold

rng = random.Random(1870)   # fixed: the file is the same every time it is generated


def n(v):
    """A number as short as it can be written without losing anything."""
    s = f'{v:.3f}'.rstrip('0').rstrip('.')
    return 0 if s in ('-0', '') else float(s)


def blob(cx, cy, rx, ry, wobble=0.18, count=9, phase=None):
    """An irregular closed outline: the centre of a rosette or a spot."""
    phase = rng.uniform(0, 6.28) if phase is None else phase
    pts = []
    for i in range(count):
        a = phase + 6.28318 * i / count
        k = 1 + wobble * math.sin(a * 3 + phase) + wobble * 0.6 * math.cos(a * 5 - phase)
        pts.append([n(cx + rx * k * math.cos(a)), n(cy + ry * k * math.sin(a))])
    return pts


def arc(cx, cy, rx, ry, start, sweep, count=11):
    """An open ring with a gap, the dark edge of a rosette."""
    pts = []
    for i in range(count):
        a = start + sweep * i / (count - 1)
        k = 1 + 0.12 * math.sin(a * 3 + cx)
        pts.append([n(cx + rx * k * math.cos(a)), n(cy + ry * k * math.sin(a))])
    return pts


def polygon(space, colour, points, alpha=1):
    return {'space': space, 'kind': 'polygon', 'color': colour, 'alpha': n(alpha), 'points': points}


def stroke(space, colour, points, width, alpha=1):
    return {'space': space, 'kind': 'stroke', 'color': colour, 'alpha': n(alpha), 'width': n(width), 'points': points}


def rosette(space, cx, cy, r, squash=1.0, paw=False):
    """A two-tone rosette: a dark ring around a warm centre; `paw` adds a dark spot beside the centre."""
    start = rng.uniform(0, 6.28)
    sweep = math.radians(rng.uniform(290, 345))
    out = [stroke(space, DARK, arc(cx, cy, r, r * squash, start, sweep), r * 0.46, 0.92),
           polygon(space, CENTRE, blob(cx, cy, r * 0.42, r * 0.42 * squash, 0.22), 0.9)]
    if paw:
        out.append(polygon(space, DARK, blob(cx - r * 0.55, cy + r * 0.35 * squash, r * 0.3, r * 0.26 * squash), 0.9))
    return out


def mirrored(marks):
    """The same marks on the other side of the cat."""
    return [dict(m, points=[[n(-x), y] for x, y in m['points']]) for m in marks]


def body():
    left = []
    # Rosettes on the flank, from the shoulder down to the hip: large ones, like the real coat.
    for cx, cy, r, squash, paw in ((-35, -58, 8.5, 1.15, False), (-43, -34, 9.5, 1.0, True),
                                  (-41, -8, 8.8, 1.1, False), (-35, 17, 7.0, 1.0, False)):
        left += rosette('body', cx, cy, r, squash, paw)
    # The chest carries smaller rosettes in two rows.
    for cx, cy, r, paw in ((-13, -62, 4.2, True), (-16, -40, 4.6, True), (-10, -18, 5.0, True), (-14, 6, 4.0, False)):
        left += rosette('body', cx, cy, r, 1.0, paw)
    return left + mirrored(left)


def head():
    # Everything is drawn on the left and mirrored, except the lines on the middle of the face.
    left = [
        # Forehead: the tabby "M" — two arcs sweeping from the top of the head out to the ear bases.
        stroke('head', DARK, [[-9, -37], [-14, -31], [-20, -24], [-24, -17]], 2.5, 0.9),
        stroke('head', DARK, [[-22, -36], [-29, -30], [-35, -24], [-40, -19]], 2.2, 0.8),
        # Around the eye: a dark lid, a light "spectacle" under it, and a dark line running out to the cheek.
        stroke('head', DARK, [[-27, -8.5], [-23, -12.5], [-17, -14], [-11, -13], [-7, -9.5]], 2.3, 0.9),
        stroke('head', CREAM, [[-26, 5.5], [-21, 8.6], [-14, 9], [-8, 6]], 2.6, 0.9),
        stroke('head', DARK, [[-26.5, -3.5], [-33, 0], [-39, 3.5]], 2.1, 0.85),
        # Spots on the cheek.
        polygon('head', DARK, blob(-30, 12.5, 2.3, 1.95, 0.2), 0.85),
        polygon('head', DARK, blob(-36.5, 17.5, 1.9, 1.6, 0.2), 0.85),
    ]
    middle = [
        # The middle of the "M", between the tops of the eyes.
        stroke('head', DARK, [[0, -37], [-1.5, -30], [0.5, -23], [0, -17]], 2.6, 0.9),
        # The bridge of the nose: two lines from the nose up between the eyes.
        stroke('head', DARK, [[-3.6, 9], [-3.2, 0], [-4, -9]], 1.7, 0.85),
        stroke('head', DARK, [[3.6, 9], [3.2, 0], [4, -9]], 1.7, 0.85),
    ]
    return middle + left + mirrored(left)


def regions():
    # The lighter belly: narrow under the chin (it has to stay behind the jaw line when the head turns),
    # a little wider over the belly, closed far outside the outline.
    chest = [
        {'x': -9, 'y': -92, 'outX': -18, 'outY': -72},
        {'x': -21, 'y': -10, 'inX': -19, 'inY': -50, 'outX': -21, 'outY': -5},
        {'x': -25, 'y': 40},
        {'x': 25, 'y': 40},
        {'x': 21, 'y': -10, 'inX': 21, 'inY': -5, 'outX': 19, 'outY': -50},
        {'x': 9, 'y': -92, 'inX': 18, 'inY': -72},
        {'x': -9, 'y': -150},
    ]
    # The muzzle and chin are lighter than the rest of the face.
    muzzle = [{'x': x, 'y': y} for x, y in blob(0, 19, 15, 12, 0.04, 16, phase=0.1)]
    # Ears: a dark rim along the outer edge and over the tip, a pale centre: a Bengal's small ears from
    # the front. Ear space: (-50,0) inner base, (50,0) outer base, (0,-100) tip.
    rim = [{'x': -62, 'y': 6}, {'x': -6, 'y': -112}, {'x': 16, 'y': -66}, {'x': 20, 'y': 6}]
    centre = [{'x': x, 'y': y} for x, y in blob(6, -30, 14, 19, 0.08, 8, phase=0.4)]
    return [
        # The body colour over the whole body, first. The app extends the top-most painted pixels of
        # every column of a custom body art up to the neck (so that the neck is coloured when the head
        # turns); without this layer it would be the dark top of the highest rosette in each column, and
        # those showed as thin dark lines under the chin.
        {'space': 'body', 'fill': GOLD, 'anchors': [
            {'x': -60, 'y': -112}, {'x': 60, 'y': -112}, {'x': 60, 'y': 30}, {'x': -60, 'y': 30}]},
        {'space': 'body', 'fill': BELLY, 'anchors': chest},
        {'space': 'head', 'fill': CREAM, 'anchors': muzzle},
        {'space': 'leftEar', 'fill': DARK, 'alpha': 0.9, 'anchors': rim},
        {'space': 'rightEar', 'fill': DARK, 'alpha': 0.9, 'anchors': rim},
        {'space': 'leftEar', 'fill': CREAM, 'anchors': centre},
        {'space': 'rightEar', 'fill': CREAM, 'anchors': centre},
    ]


def limbs_and_tail():
    m = []
    for space in ('leftArm', 'rightArm'):
        # Bars across the leg and a spot between them.
        for x, w in ((24, 2.6), (45, 3.0), (66, 2.8)):
            m.append(stroke(space, DARK, [[x, -9], [x + 3.5, 0], [x + 1.5, 9]], w, 0.88))
        m.append(polygon(space, DARK, blob(36, 2, 2.4, 3.6, 0.15), 0.8))
        m.append(polygon(space, DARK, blob(58, -2, 2.2, 3.2, 0.15), 0.8))
    # The tail: three rings; the dark tip comes from palette.tailTip.
    for x, a in ((20, 0.8), (42, 0.85), (64, 0.9)):
        m.append(stroke('tail', DARK, arc(x, 0, 2.2, 9.5, math.radians(200), math.radians(320), 7), 3.2, a))
    return m


def document():
    return {
        'formatVersion': 1,
        'minAppVersion': '1.4.4',
        'name': 'Бенгальский кот',
        'author': 'KuroCat',
        'palette': {
            'body': GOLD, 'bodyShade': GOLD_DARK, 'legs': GOLD, 'tail': GOLD, 'tailTip': DARK,
            'earOuter': GOLD_DARK, 'earInner': '#E2B98C',
            'nose': '#B5533B', 'mouth': '#4A3328CC',
            'iris': IRIS,
            'whiskers': '#4F3B2DB3', 'crease': '#6B4A2E99',
            'stripes': DARK,
        },
        'shape': {
            'build': 'sleek', 'bodyWidth': 0.98, 'earSize': 0.9, 'earPointiness': 0.9, 'tailLength': 1.15,
        },
        'headSurface': 'dome',
        'regions': regions(),
        'marks': body() + head() + limbs_and_tail(),
    }


def text(doc):
    out = json.dumps(doc, ensure_ascii=False, indent=1)
    # keep each point on one line so the file stays readable
    return re.sub(r'\[\n\s*(-?[\d.]+),\n\s*(-?[\d.]+)\n\s*\]', r'[\1, \2]', out) + '\n'


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--check', action='store_true')
    args = p.parse_args()
    data = text(document())
    if args.check:
        if not OUT.exists() or OUT.read_text(encoding='utf-8') != data:
            raise SystemExit(f'Generated skin is stale: {OUT.relative_to(ROOT)}')
        print('skins/bengal.kurocat is up to date')
    else:
        OUT.parent.mkdir(parents=True, exist_ok=True)
        OUT.write_bytes(data.encode('utf-8'))
        print(f'Generated {OUT.relative_to(ROOT)} ({len(data.encode("utf-8"))} bytes, '
              f'{len(document()["marks"])} marks)')
