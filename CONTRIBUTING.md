# Contributing

The Machinedrum Editor and the Monomachine Editor are free software under the GNU General Public License, version 3
([LICENSE.md](LICENSE.md)). Bug reports, ideas and code are welcome.

## Report a bug

1. In the editor, choose **Help > Save Diagnostics**. It writes one zip with the logs, the versions and your audio and
   MIDI settings. It holds no part of your ROM.
2. Send it with what you did, what you expected and what happened: on GitHub, on
   [Discord](https://discord.gg/8xwXwBHbtn) (#bugs) or through https://mdmm.dev/contact/.

Known bugs and their state are in [doc/release/BUGS.md](doc/release/BUGS.md), ideas in
[doc/release/IDEAS.md](doc/release/IDEAS.md).

## Never send a ROM

Do not attach, link or ask for a ROM, an OS update or any other firmware, in a report, a pull request or on Discord.
The editors read the ROM of the machine you own. A post with firmware in it is removed.

## Send code

- Talk about a larger change first, on Discord or in an issue.
- One subject per pull request, against `main`, with a line that says how you checked it.
- `scripts/mdmm-dev.sh` builds, [doc/modern-ux/FOUNDATION.md](doc/modern-ux/FOUNDATION.md) explains the parts, and
  [doc/release/DEV-CYCLE.md](doc/release/DEV-CYCLE.md) the tests. The unit tests and the page journeys
  (`node scripts/mdmm-page.mjs both`) need no ROM. The firmware tests need your own; the maintainer runs them too.
- A change to the emulation must leave the sound as it is, unless changing it is the point and the text says so.
- Your code comes in under GPL-3.0, and you must have the right to give it. Name the source and the licence of code
  that is not yours, and add it to [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
- No data of the original machines: `scripts/mdmm-check-no-original-data.sh` checks a branch.

Changes to the emulator itself often fit better in its own projects,
[Gearmulator](https://github.com/dsp56300/gearmulator) and
[gearmulator-md-mm](https://github.com/joelanders/gearmulator-md-mm).
