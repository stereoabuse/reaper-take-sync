# reaper-take-sync

A REAPER extension that finds where each of your takes sits inside one long recording of the same session (a room recorder, a camera's audio, a phone, a second interface) and puts the matching section of that recording under each take, sample-aligned and drift-corrected.

## Use

1. Put the long recording on any track.
2. Select the long recording's item plus **one item per take** to line up (room or overhead takes match best).
3. Run **Take Sync: Align long recording to selected items** from the Actions list.

The longest selected item is treated as the long recording. For each take, a new item appears on a track named `Synced`, at the same position and length as the take's item. Nothing is rendered: each item plays the right part of the original file, with a tiny playback-rate tweak that cancels clock drift between the two devices. A report opens in the ReaScript console; anything marked `WARNING` should be checked by ear (often a song that was played more than once).

## Build

Needs the Xcode command line tools.

```bash
make            # build/reaper_take_sync.dylib (arm64 + x86_64)
make test       # synthetic alignment test
make install    # copy into ~/Library/Application Support/REAPER/UserPlugins
```

Restart REAPER after installing.

## How it works

- **Coarse:** both recordings are reduced to a 500 Hz "onset" curve (when hits happen), and the take's curve is slid along the long recording's with FFT cross-correlation.
- **Fine:** up to 12 five-second windows through the take are matched against the long recording with GCC-PHAT, giving sub-sample offsets. A line fitted through them gives the offset and clock drift.

The first `make` clones Cockos's REAPER SDK into `reaper-sdk/`, with WDL in `reaper-sdk/WDL` (only `swell.h` is used). Neither is committed.

## License

MIT. See [LICENSE](LICENSE).
