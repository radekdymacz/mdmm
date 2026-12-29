#!/usr/bin/env python3
"""The user guide's pictures, taken again from the page tier: the editors' pages with the stub machine
(scripts/mdmm-page.mjs), so no ROM is needed and no picture shows anything out of one (its kits, songs, samples).
Every ![caption](shot:name) of doc/guide is looked up in the journeys: the journey that takes the snapshot "name",
or, for "e2e-<journey>", that journey at its proof moment. Each journey runs in a page and a host of its own, from
the same start, so a picture is the same each time. The pictures go to temp/shots/<name>.webp (1440 px wide);
then run scripts/mdmm-guide.mjs, which copies them beside the guide.
  scripts/mdmm-guide-shots.py [--jobs N] [--version V] [--logs DIR] [name ...]
  --jobs N     journeys at once per editor (default 2)
  --version V  the version the page shows in its header (default: the editors' own)
  --logs DIR   play nothing: render from the pages' logs of an earlier run (it prints the folder when a picture is missing)
  name ...     only these pictures
Prints the pictures it could not take, and exits 1 when there are any.
Environment: MDMM_CHROME, MDMM_CHROME_ARGS, MDMM_STUB_HOST as scripts/mdmm-page.mjs. Needs Pillow (python3 -m pip install pillow)."""
import argparse, glob, os, re, shlex, shutil, subprocess, sys, tempfile
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKINS = os.path.join(ROOT, 'source/elektron/md/mdJucePlugin/skins')
OUT = os.path.join(ROOT, 'temp/shots')
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--jobs', type=int, default=2)
ap.add_argument('--version', default='')
ap.add_argument('--logs', default='')
ap.add_argument('names', nargs='*')
opt = ap.parse_args()

def wanted():
    """the guide's picture names that are snapshots (the others are pictures of the site)"""
    names = set()
    for f in glob.glob(os.path.join(ROOT, 'doc/guide/m[dm]/*.md')) + [os.path.join(ROOT, 'doc/guide/start.md'), os.path.join(ROOT, 'doc/guide/keys.md')]:
        names.update(re.findall(r'\]\(shot:([\w-]+)\)', open(f, encoding='utf-8').read()))
    return sorted(n for n in names if not os.path.exists(os.path.join(ROOT, 'site/public/shots', n + '-1440.png')))

def takers():
    """snapshot name -> the journey that takes it, read off the journeys' sources"""
    by = {}
    for f in ('mdStudio/mdDeskJourneys.js', 'mmStudio/mmJourneys.js'):
        journey = None
        for m in re.finditer(r'name: ?"(m[dm]-[\w-]+)"|snapshot\("([\w-]+)"\)', open(os.path.join(SKINS, f), encoding='utf-8').read()):
            if m.group(1): journey = m.group(1)
            elif journey: by.setdefault(m.group(2), journey)
    # the shared journeys name theirs by the editor (deskJourney.js)
    for ed in ('md', 'mm'): by[ed + '-cpu-meter'] = by[ed + '-cpu-details'] = ed + '-shots-cpu'
    return by

by, plan, missing = takers(), {}, []
for n in opt.names or wanted():
    if n.startswith('e2e-'): plan[n] = n[4:]
    elif n in by: plan[n] = by[n]
    else: missing.append(n + ': no journey takes it')

os.makedirs(OUT, exist_ok=True)
work = os.path.abspath(opt.logs) if opt.logs else tempfile.mkdtemp(prefix='mdmm-guide-shots-')
env = dict(os.environ, **({'MDMM_PAGE_VERSION': opt.version} if opt.version else {}))
runs = []
for ed in ('md', 'mm'):
    journeys = sorted({j for j in plan.values() if j.startswith(ed + '-')})
    if journeys and not opt.logs:
        runs.append(subprocess.Popen(['node', os.path.join(ROOT, 'scripts/mdmm-page.mjs'), '--shots', '--isolate', '--tier', 'all', '--jobs', str(opt.jobs),
                                      '--timeout', '120', '--out', os.path.join(work, ed), ed, 'journey-' + ','.join(journeys)], env=env, stdout=subprocess.DEVNULL))
for r in runs: r.wait()

# only the pieces of the pictures wanted
parts = [os.path.join(work, 'snaps-%d.log' % i) for i in range(4)]
to = [open(p, 'w', encoding='utf-8') for p in parts]
for f in glob.glob(os.path.join(work, 'm[dm]/**/page.log'), recursive=True):
    for line in open(f, encoding='utf-8', errors='replace'):
        m = re.search(r'SNAP (\S+) \d+/\d+ ', line[:200])
        if m and m.group(1) in plan: to[sum(map(ord, m.group(1))) % len(to)].write(line)
for f in to: f.close()
# Chrome's extra flags: mdmm-snap.py takes a binary only
chrome = env.get('MDMM_CHROME') or next(filter(None, map(shutil.which, ('google-chrome', 'chromium', 'chromium-browser'))), '')
if chrome: env['MDMM_CHROME'] = chrome
if chrome and env.get('MDMM_CHROME_ARGS'):
    wrap = os.path.join(work, 'chrome')
    with open(wrap, 'w') as f: f.write('#!/bin/sh\nexec %s %s "$@"\n' % (shlex.quote(chrome), env['MDMM_CHROME_ARGS']))
    os.chmod(wrap, 0o755)
    env['MDMM_CHROME'] = wrap
pngs = os.path.join(work, 'png')
renders = [subprocess.Popen([sys.executable, os.path.join(ROOT, 'scripts/mdmm-snap.py'), pngs, p], env=env, stdout=subprocess.DEVNULL) for p in parts]
if any([r.wait() for r in renders]): sys.exit('scripts/mdmm-snap.py failed; the pages\' logs: ' + work)
for n in sorted(plan):
    png = os.path.join(pngs, n + '.png')
    if not os.path.exists(png):
        missing.append('%s: journey %s left no picture (it failed or was skipped)' % (n, plan[n]))
        continue
    im = Image.open(png).convert('RGB')
    im.resize((1440, round(im.height * 1440 / im.width)), Image.LANCZOS).save(os.path.join(OUT, n + '.webp'), quality=88, method=6)
print('%d pictures in %s' % (len(plan) - sum(1 for m in missing if m.split(':')[0] in plan), os.path.relpath(OUT, ROOT)))
for m in missing: print('MISSING ' + m)
if missing: print('the pages\' logs: ' + work)
elif not opt.logs: shutil.rmtree(work)
sys.exit(1 if missing else 0)
