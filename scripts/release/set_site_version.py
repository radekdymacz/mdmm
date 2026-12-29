#!/usr/bin/env python3
"""Set the version in site/public/config.js: its `version:` and `edition:` lines and the download addresses.

  python3 scripts/release/set_site_version.py 0.3.3 [site/public/config.js]
  python3 scripts/release/set_site_version.py 1.0.0-rc5 [site/public/config.js]

A full release: no edition, downloads from releases/latest. A release candidate: the edition "1.0 RC5", and downloads from
its own tag, because GitHub's "latest" never is a pre-release.

Fails unless exactly one version line is there. Prints "unchanged" when it already says that version.
"""

import re
import sys

if len(sys.argv) not in (2, 3) or not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)?", sys.argv[1]):
    print(__doc__)
    sys.exit(2)
version = sys.argv[1]
path = sys.argv[2] if len(sys.argv) == 3 else "site/public/config.js"
with open(path, encoding="utf-8") as f:
    text = f.read()
line = re.compile(r'^(\s*version:\s*")([^"]*)(",)', re.M)
found = line.findall(text)
if len(found) != 1:
    sys.exit("expected one version line in %s, found %d" % (path, len(found)))
text2 = line.sub(lambda m: m.group(1) + version + m.group(3), text)
rc = re.fullmatch(r"([0-9]+\.[0-9]+)\.([0-9]+)-rc([0-9]+)", version)
edition = "" if not rc else "%s%s RC%s" % (rc.group(1), "" if rc.group(2) == "0" else "." + rc.group(2), rc.group(3))
text2 = re.sub(r'^(\s*edition:\s*")[^"]*(",)', lambda m: m.group(1) + edition + m.group(2), text2, flags=re.M)
text2 = re.sub(r"/releases/(?:latest/download|download/mdmm-v[^/\"]+)/",
               "/releases/download/mdmm-v%s/" % version if rc else "/releases/latest/download/", text2)
if text2 == text:
    print("unchanged: " + version)
    sys.exit(0)
with open(path, "w", encoding="utf-8") as f:
    f.write(text2)
print("%s -> %s" % (found[0][1], version))
