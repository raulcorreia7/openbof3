# Disc media playback

The [campaign session](../plans/full-transparent-port.md#audio-and-profile-ownership) supplies its own movie and continuous 44.1 kHz mix. The rest of this page describes the comparison importer used by `make run-legacy`.

## Listen to a track or play the opening

The importer supports media previews for callers with a media picker. The current [comparison client](client.md) has no field menu for browsing them. Up and Down move one row, Left and Right move nine, and the shoulder buttons or Q and E move 100. Confirm starts the selected asset. Browsing leaves playback unchanged. A selected music sequence loops. A preview pauses the current score. The score resumes at the same sample after a one-shot effect, XA track or movie, or when you close the picker.

The windowed client plays the disc opening automatically using the built-in PS1 STR/MDEC decoder. Press Start (Tab) to skip the opening or pass `--movie none` to start at the title. Offscreen runs start at the title by default. Use `--movie disc` to exercise the disc opening explicitly in either mode. To play a local remastered WebM (AV1+Opus) cutscene, pass `--movie intro.webm`. Confirm or Cancel skips a local movie.

The [native boot loader](../../games/bof3/importer/src/boot.cpp) reads the USA disc’s `SYSTEM.CNF` boot entry and maps the PS-X EXE text segments using their load addresses and sizes. It reads `g_LogoExePath` at `0x80149800` in the boot program. In the loaded `LOGO.EXE`, the scheduler word at `0x801d8bb0` selects physical sector 186252. This resolves to `logo/capcom30.str`. The loader treats both executables as data. It does not emulate the CD retry loop, MDEC buffer latency or hardware volume ramps.

The opening draws through frame 220 per `Logo_DrawFrame`. The media browser retains the complete 231-frame stream. The client presents each opening frame twice at 60 Hz. The first title tick follows the last black frame or the Start press. The client consumes that press so it cannot also skip the mural. In-game media previews keep their existing simulation clock.

The [retail boot test](../../games/bof3/tests/retail_boot_and_dauna.py) checks every movie index, the title clock, Confirm during playback, Start to skip and audio on a dummy device. It compares decoded GPU pixels at the first frame, motion, settled logo and final black against native-size reference hashes. The [decoder test](../../games/bof3/importer/tests/media_overlays_parity_test.cpp) covers all 231 RGBA frames, including the tail available in the media browser.

## Catalog and decoding

The optional [disc adapter](../../games/bof3/importer/src/sound.cpp) indexes the supplied USA disc at startup. The 7,032 menu entries retain archive and slot identities, including repeated recordings in different banks.

| Group  | Entries | Source                                                                                                    |
| ------ | ------: | --------------------------------------------------------------------------------------------------------- |
| Music  |     290 | Sequences containing notes from 119 SEP packages. The other 186 sequences contain only control events.    |
| Sample |   6,712 | Individual SPU ADPCM samples in 1,020 VAB banks. The adapter omits 55 empty slots and 1,618 silent slots. |
| XA     |      29 | Separate channels from the magic, scenario and voice streams.                                             |
| Movie  |       1 | The 231-frame, 320 × 240 opening at 30 fps with its own stereo XA audio.                                  |

`bgm019` slot 0 plays programs 12 and 13, which are missing from its local bank. The USA disc also contains the same score bytes and timing in `bgm108` slot 2. Playback uses the score from `bgm019` and the matching instruments from `bgm108`. The software mixer interprets notes, volume, pan, pitch bends and sample loops. The mixer does not emulate hardware envelopes or reverb.

[Stream decoding](../../games/bof3/importer/src/streams.cpp) reads the original Mode 2 sectors. The adapter decodes four-bit mono and stereo XA ADPCM using separate channel histories and resamples to 48 kHz, and decodes retail PS1 STR/MDEC v2 video frames natively with a built-in C++23 IDCT + YCbCr→RGBA decoder (zero FFmpeg dependency). External remastered WebM cutscenes (AV1 video + Opus audio) decode through system `dav1d` and `libopus`.

## Music and effects during play

The [field adapter](../../games/bof3/importer/src/field_music.cpp) reads the USA executable’s room directory at file offset `0xeb164`. Its 666 rectangles span all 200 maps. The first matching rectangle supplies the room ID and either a direct music index or a flag-dependent selection. The adapter resolves the 165 score entries at `0xebeb8` through the disc sector table. For example, `area002` selects `bgm004` slot 1. An explicit silent entry stops music.

The game module (audio routing ownership transfer is tracked in [`full-transparent-port.md`](../plans/full-transparent-port.md)) requests score changes as the player moves, story flags change and encounters start or finish. The two tables in `game.emi` at offsets `0x37f8c` and `0x3806c` select encounter packages. Ordinary battles switch from `battle` to `battle2` at chapter 8. Slot 0 accompanies combat, slot 1 victory and slot 2 defeat. Eight encounter IDs retain the field score. The victory sequences for `boss052` and `boss055` contain no notes. The catalog preserves both as silence.

The title uses `demo.emi` slot 0. Menu actions and combat impacts play layered type-8 cues from the common and battle VAB banks. The impact cue is a game-side assignment. The module does not yet follow individual animation sound commands or every scripted audio change. The picker exposes the remaining catalog independently.

### Gene discovery

The discovery scene in `game.emi` at offset `0x12c98` starts XA cue 9 (`XA  s_xa00 / 2`). The [disc decoder](../../games/bof3/importer/src/streams.cpp) checks the scenario file number and cue directory in `SLUS_004.22` at offsets `0xed230` and `0xed9c4`. Two channel changes precede cue 9. It starts at the first audio sector on channel 2 and has 90 interleaved groups of eight sectors.

The disc player ends playback 150 physical sectors before the following group boundary. At double speed, the remaining 570 sectors last 3.8 seconds, or 228 simulation ticks. The mixer plays 182,400 stereo frames at 48 kHz, then continues the paused score at its next sample.

## Lifetime and verification

The [client media player](../../engine/hosts/client/media.cpp) requests assets from the loaded adapter. A selected track decodes on a worker. Playback starts when the client publishes the completed buffer. The audio callback acknowledges each switch before the producer can reuse the previous buffer. The callback stream closes before the client releases the buffers, and pending work finishes before the adapter unloads.

Offscreen frames report the requested score in `score`, the catalog entry playing in the callback in `active_media`, and the number of effects triggered this frame in `cues`. Zero can mean the startup score or silence.

The [disc media tests](../../games/bof3/importer/tests/media_overlays_parity_test.cpp) check catalog counts, sound output, sample rates, movie timing and frame changes. The test needs `BOF3_DISC` to exercise the disc paths.

For a slower audit, build the release tests and run `BOF3_AUDIT_MEDIA=1 ctest --test-dir build/linux-release -R games_bof3_media_overlays_parity --output-on-failure` with `BOF3_DISC` set. The test decodes every catalog entry and checks the mixer output for non-silent frames.
