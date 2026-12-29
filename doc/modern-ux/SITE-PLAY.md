# The editors on mdmm.dev

| Address | What |
|---|---|
| `/play/` | Choose an editor |
| `/play/machinedrum/`, `/play/monomachine/` | A thin bar with the editor in a frame. Under 900 px wide: a message first |
| `/play/app/*.html` | The two editor files. Not in git: `site/play.json` holds their SHA-256 |

## Look at it on this computer

```
node scripts/mdmm-site-preview.mjs                 # our own sounds, as published
node scripts/mdmm-site-preview.mjs --pages DIR     # the pair in DIR, read in place
node scripts/mdmm-site-preview.mjs --lan           # also https on the home network, for a phone or tablet
```

Without `--lan` it listens on 127.0.0.1 only. `--pages` is the one switch for a pair with the original demo songs. Such a pair is
never copied into the site: `mdmm-site-play.mjs` refuses it, and `wrangler deploy` runs that check first.

## A new pair

1. Build the pair with our own sounds.
2. `node scripts/mdmm-site-play.mjs accept DIR` writes the new hashes to `site/play.json`. Commit that file.
3. `node scripts/mdmm-site-play.mjs put DIR` copies the pair into the site.

## What the host needs

- Files of 5 to 10 MB. Cloudflare allows 25 MiB per file.
- https (the browser needs it for sound worklets), and the `/play` rules in `site/public/_headers`.
- No cross-origin isolation.

## Open before 1.0

The release workflow deploys from a clean checkout. The two editor files are not there, so the check stops the deploy.
Put them where the workflow can fetch them (for example on the GitHub release) and add a `put` step, or deploy by hand.
