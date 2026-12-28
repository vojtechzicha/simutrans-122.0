#!/usr/bin/env python3
"""Placeholder road signs for the scenario street_signs_facing (documentation/fork-features/street-signs.md).

  python3 make_signs.py MAKEOBJ     writes tests/addons/fork-street-signs-placeholder.pak

Each sign is a post with a square: blue one way, red no entry, coloured from the front, grey from behind (a different grey for each kind: the game keeps equal pictures once). The
real ones are in the owner's pakset (VZ-Signs-*, repo simutrans-custom-czech-pak128). Needs Pillow.
"""
import os, subprocess, sys, tempfile
from PIL import Image, ImageDraw

BG = (231, 255, 255)
# where a sign stands that is read by drivers coming from there, and whether we see its front (the view is from the south-east)
END = {'N': (69, 66, 0), 'S': (59, 125, 1), 'W': (5, 93, 0), 'E': (123, 98, 1)}
BACK = {'N': 'S', 'S': 'N', 'W': 'E', 'E': 'W'}
# the roundabout sign stands on the ring behind an arm: at the end where the ring's traffic comes in, turned to the arm
ARM = {'N': 0, 'S': 1, 'W': 1, 'E': 0}


def post(d, x0, end, colour, front=None):
    x, y, seen = END[end]
    seen = seen if front is None else front
    d.rectangle((x0 + x - 1, y - 24, x0 + x, y), fill=(150, 154, 158))
    d.rectangle((x0 + max(x - 4, 0), y - 30, x0 + min(x + 3, 127), y - 23), fill=colour if seen else tuple(100 + c // 8 for c in colour))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out = os.path.join(here, '..', '..', 'tests', 'addons', 'fork-street-signs-placeholder.pak')
    blue, red = (20, 84, 200), (216, 28, 40)
    one = [[(k, blue)] for k in 'NSWE']
    no = [[(BACK[k], red)] for k in 'NSWE']
    signs = {
        'OneWay': (one, [], ''),
        'NoEntry': (no, [], 'faces_exit=1\n'),
        'OneWay-NoEntry': ([a + b for a, b in zip(one, no)], one + no, 'faces_exit=1\n'),
        'Minimum': ([[(k, (60, 60, 220))] for k in 'NSWE'], [], 'min_speed=50\n'),
        'Choose': ([[(BACK[k], (30, 140, 90))] for k in 'NSWE'], [], 'free_route=1\nfaces_exit=1\n'),
        'RoundAbout': ([[(k, (20, 160, 200), ARM[k])] for k in 'NSWE'], [], ''),
    }
    with tempfile.TemporaryDirectory() as t:
        for n, (images, parts, extra) in signs.items():
            name = 'ForkTest-Street-' + n
            im = Image.new('RGB', (128 * 12, 256), BG)
            d = ImageDraw.Draw(im)
            for i, posts in enumerate(images + parts):
                for p in posts:
                    post(d, 128 * i, *p)
            d.rectangle((128, 128, 159, 159), fill=signs[n][0][0][0][1])
            im.save(os.path.join(t, name + '.png'))
            with open(os.path.join(t, name + '.dat'), 'w') as f:
                f.write(f'obj=roadsign\nname={name}\ncopyright=fork test\nwaytype=road\n{'' if n in ('Minimum', 'Choose') else 'single_way=1' + chr(10)}{extra}offset_left=0\ncost=1\n')
                f.writelines(f'Image[{i}]={name}.0.{i}\n' for i in range(4))
                f.writelines(f'part[{i}]={name}.0.{i + 4}\n' for i in range(len(parts)))
                f.write(f'cursor={name}.1.0\nicon=> {name}.1.1\n')
        subprocess.run([os.path.abspath(sys.argv[1]), 'pak128', 'out.pak'] + [f'ForkTest-Street-{n}.dat' for n in signs], cwd=t, check=True, stdout=subprocess.DEVNULL)
        with open(os.path.join(t, 'out.pak'), 'rb') as a, open(out, 'wb') as b:
            b.write(a.read())
    print(os.path.normpath(out), os.path.getsize(out), 'bytes')


main()
