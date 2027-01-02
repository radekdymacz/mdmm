# The editors on mdmm.dev

| Address | What |
|---|---|
| `/play/` | A thin bar with both editors in a frame. They have their own MD / MM switch. Under 900 px wide: a message first, which offers the phone version |
| `/play/machinedrum/`, `/play/monomachine/` | The same, with that editor in front. `#md` and `#mm` on `/play/` do that too |
| `/play/app/phone` | Both machines, made for a phone. Every `/play/` address sends a phone there (touch, and the short side of the screen under 600 px); `#md` or `#mm` opens that machine |
| `/play/app/*.html` | The two editor files. Not in git: `site/play.json` holds their SHA-256 |

The phone page starts without a network: `phone-sw.js` keeps the last page seen and always asks for the newest one first.
`mdmm-site-play.mjs` puts one tag into the site's copy of the page that switches this on. The pinned file has no tag.

## Look at it on this computer

```
node scripts/mdmm-site-preview.mjs                 # our own sounds, as published
node scripts/mdmm-site-preview.mjs --pages DIR     # the pair in DIR, read in place
node scripts/mdmm-site-preview.mjs --lan           # also https on the home network, for a phone or tablet
```

Without `--lan` it listens on 127.0.0.1 only. `--pages` is the one switch for a pair with the original demo songs. 

`accept DIR TAG --with-original` marks those files in `site/play.json`, by SHA-256; any other page with
that data is refused. Such a page never goes into git, only to the release and the host.

## A new pair, and the deploy

The two editor files and the two guide PDFs are not in git. They are assets of the GitHub release, and `site/play.json`
pins the release's tag and each file's SHA-256. On the release the pages are called `mdmm-Both-Editors-Browser.html`
and `mdmm-Phone-Browser.html`; the PDFs keep their names. The site does not use the pages with one editor.

A repair between two releases: `node scripts/mdmm-site-play.mjs newer DIR phone --with-original` (or `editors`) puts a newer page on the
site only. It is pinned under `newer` in `site/play.json`; the release and its sums stay. The next `accept` ends it. No release holds
such a page, so keep DIR: `put DIR` takes it from there.

1. Build the pair with our own sounds. Make the PDFs: `scripts/mdmm-guide.mjs`, `scripts/mdmm-guide-pdf.sh`, `scripts/mdmm-guide.mjs`.
2. `node scripts/mdmm-site-play.mjs accept DIR TAG` checks the files, writes `site/play.json` and copies the pair into the
   site. Commit that file. With TAG `none` the pair is for a preview only, and a deploy stops.
3. Put the four files on the release.
4. Version, name and download addresses: `python3 scripts/release/set_site_version.py 1.0.0-rc5` (or `1.0.0`: the
   release workflow does that). Notes pages: `make_release_pages.py --date VERSION=DATE` when the tag is not there yet.
5. When the release is public: `cd site && npx wrangler deploy`. It runs `mdmm-site-play.mjs fetch` first: that takes the
   four files from the release unless they are there, and stops if one is not the pinned file. A release candidate is
   deployed by hand: the release workflow leaves pre-releases alone, and `latest.json` stays at the last full release.

## What the host needs

- Files of 5 to 10 MB. Cloudflare allows 25 MiB per file.
- https (the browser needs it for sound worklets), and the `/play` rules in `site/public/_headers`.
- No cross-origin isolation.
