# reaper-h4n-align

A REAPER extension that finds where each song you recorded through the interface sits inside one long H4n (room recorder) file and puts the matching section of the H4n recording under it, sample-aligned and drift-corrected.

## Use

1. Put the whole H4n file on any track.
2. Select the H4n item plus **one item per song** (the room or overhead takes match best).
3. Run **H4n: Align H4n recording to selected song items** from the Actions list.

The longest selected item is treated as the H4n recording. For each song, a new item appears on a track named `H4n`, at the same position and length as the song's item. Nothing is rendered: each item plays the right part of the original H4n file, with a tiny playback-rate tweak that cancels clock drift. A report opens in the ReaScript console; anything marked `WARNING` should be checked by ear (often a song you played more than once).

## Build

Needs the Xcode command line tools.

```bash
make            # build/reaper_h4n_align.dylib (arm64 + x86_64)
make test       # synthetic alignment test
make install    # copy into ~/Library/Application Support/REAPER/UserPlugins
```

Restart REAPER after installing.

## How it works

- **Coarse:** both recordings are reduced to a 500 Hz "onset" curve (when hits happen), and the song's curve is slid along the H4n's with FFT cross-correlation.
- **Fine:** up to 12 five-second windows through the song are matched against the H4n audio with GCC-PHAT, giving sub-sample offsets. A line fitted through them gives the offset and clock drift.

The first `make` clones Cockos's REAPER SDK into `reaper-sdk/`, with WDL in `reaper-sdk/WDL` (only `swell.h` is used). Neither is committed.
