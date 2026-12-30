# TakeCheck benchmarks

English · [日本語](benchmarks.ja.md) · [TakeCheck](../README.md)

The timing fields below describe the current CLI. The performance tables come from older builds and synthetic videos. Use the same inputs and options when comparing builds.

## Read the timing fields

`data.calls[].inference` reports the time spent on one worker request in milliseconds. For each benchmark case, `bench` sums the calls within each run by field and reports the median and 95th percentile across runs that performed inference.

| Field | What it measures |
|---|---|
| `setup_ms` | Initializing inference state |
| `image_load_ms` | Loading RGB input or reading preview JPEGs and identifying images |
| `prepare_ms` | Preprocessing images and text, including tokenization |
| `vision_ms` | Computing or reusing image features |
| `prefill_ms` | Processing the input and waiting for synchronization before generation |
| `generation_ms` | Generating the response and checking the JSON |
| `sampling_ms` | Time within generation spent selecting tokens and applying the grammar |

`vision_and_prefill_ms` sums the first five fields. `generation_ms` already includes `sampling_ms`. Timers run on the CPU, so a later stage can include time spent waiting for concurrent GPU work. Frame extraction and conversion for transfer count toward the caller's `timings.input_ms`.

`image_tokens` counts image tokens, `temporal_pairs` lists frame pairs processed together and `vision_cache_hits` counts feature reuse. To measure fresh inputs, load the model first and use `--refresh`. Compare the selected frames, response and generated token count alongside timing.

- `scan_track` includes tracking and creation of the contact sheet.
- With `--prompt`, `analyze_track` measures the action summary, `verify_fast` measures the first verification pass and `verify_auto` includes the summary and follow-up checks.
- Each of these four cases runs once to warm up and five times with `--refresh`. The measured runs exclude cold start.

For `verify --auto`, `data.timings` breaks down the summary, first pass and follow-up work into `summary_ms`, `fast_check_ms` and `refine_ms`. Use `total_ms` to include reading the video and saving evidence. For the same prompt, inspect the frames behind the conditions in `data.automation.resolved`. A lower count of pending checks alone cannot tell you whether the decisions improved.

When `data.calls[].inference.sequences` is 2, the summary and the first check share one request. Its time counts toward `fast_check_ms` and its images count once. `generated_tokens` counts tokens across both responses. `generation_steps` counts decoding iterations, each of which can produce one token per active response. `prefix_tokens_reused` counts reuse across requests only.

For a slow first tracking run, examine `vision_setup_ms` for the startup probe and detector setup, `vision_first_ms` for the first frame, and `vision_total_ms` for all detection work including that frame. Detection overlaps indexing, so adding those times to the total would count work twice. `data.calls[].inference.prefix_tokens_reused` counts matching tokens at the start of the summary and verification inputs that the worker reused.

A separate process probes Vision with a blank image. If it has not responded after 400 ms, TakeCheck prefers CPU detection for subsequent tracking and sets `vision_cpu_fallback` to `true`. This timeout applies only to the probe. Clip length and system load affect total time.

## Historical test setup

The measurements below predate changes to video loading and range analysis. The current `bench` command also measures `scan_range`. With `--prompt`, it measures `analyze_fast` and times fresh and cached descriptions of the first 32, 120 and 240 frames, skipping ranges longer than the input.

The tests ran on an Apple M4 Pro with 24 GiB of memory, using an arm64 Release build. FFmpeg's `testsrc2` generated a 10-second 1920 × 1080 H.264 SDR clip at 24 fps with a 48-frame GOP. The [raw results](../bench/results.json) include individual timings, the input hash and the software and model revisions.

## Frame extraction and scanning

`takecheck bench fixtures --prompt fixtures/red.txt --json` ran each operation once before 20 timed runs. Timing began at child process launch and included reading the JSON and checking the start of any output file. All 100 runs of the five video operations succeeded.

| Operation | Median (ms) | p95 (ms) | Max (ms) | Peak (MB) |
|---|---:|---:|---:|---:|
| Read video information | 17.87 | 18.59 | 19.97 | 5.5 |
| Create a PNG of frame 123 | 91.18 | 97.66 | 108.47 | 36.8 |
| Retrieve the cached PNG | 4.94 | 5.21 | 6.59 | 3.1 |
| Create a contact sheet | 183.82 | 186.38 | 187.20 | 39.0 |
| Scan all frames at reduced resolution | 227.22 | 230.10 | 235.73 | 19.7 |

Peak memory is the maximum physical footprint reported by the CLI just before returning, in decimal MB. Both PNG cases reused the frame index. For a new PNG, median times across 20 runs were 51.29 ms to decode, 6.67 ms to convert color and 10.92 ms to write the image.

A separate test exported frames 123 through 127 as five full-resolution PNGs in a median of 113.33 ms. Image conversion and writes overlap, so their cumulative times do not add up to elapsed time.

On five synthetic videos with visible frame numbers, all 456 frame numbers and presentation timestamps matched sequential FFmpeg decoding. Tests checked selection at each frame's start and 1 µs on either side. Inputs covered H.264, HEVC, variable frame rate, a long GOP and rotation.

## Model operations

The first `analyze` call took 5.50 seconds, including 0.64 seconds to load the model. That cold start was measured once. With the model loaded, each operation ran once to warm up and then 20 times for measurement. All runs completed.

| Operation | Median (ms) | p95 (ms) | Max (ms) |
|---|---:|---:|---:|
| Describe frame 123 | 826.78 | 834.94 | 838.82 |
| Retrieve a cached description | 5.01 | 5.39 | 5.44 |
| Analyze the clip from eight images | 4886.96 | 5292.96 | 6000.13 |
| Analyze and verify a prompt | 5263.16 | 5378.52 | 5394.28 |
| Retrieve cached verification | 8.21 | 8.61 | 9.63 |

The single-frame test used `describe --range 123:123`. Fresh descriptions, analyses and verifications used `--refresh`. Cached runs retrieved stored results. Times include CLI startup.

Full-clip analysis finished in under five seconds in 15 of 20 runs. Median times were 2.48 seconds for image and text evaluation and 2.06 seconds for generation. The worker's peak physical footprint was 1.069 GB, and the largest reported Metal allocation at response time was 4.270 GB. These measures overlap.

The Japanese prompt asked whether blue appeared after red. The clip showed multiple colors at once without a single clear transition. All 20 runs returned `review`. Color measurements resolved this step without another model call. Prompts requiring further verification and evidence extraction can take longer.

## Results from an earlier build

On a six-second numbered clip, TakeCheck saved frames 74 and 75 around a red-to-blue transition. It returned `review` for a yellow square's direction because the model's answer conflicted with the measured positions. One run took 13.09 seconds, including 6.00 seconds to load the model. Exporting the cached result and evidence to a new directory with `--out` took a median of 9.47 ms across 20 runs.

### Batch of 20 clips

`node bench/batch.mjs build/takecheck` processed twenty H.264 clips, each about two seconds long at 320 × 180 and 24 fps. Ten switched from red to blue and ten reversed the order. The transition ranged from frame 12 to frame 31. The same Japanese prompt asked whether blue followed red.

Starting with the worker stopped, the batch took 73.55 seconds. All expected verdicts matched, with ten `match` and ten `mismatch` results. All 20 repeated requests hit the cache and took a combined 42.52 ms.

One worker loaded the model in 0.43 seconds. Its peak physical footprint was 1.021 GB, while the largest reported Metal allocation was 4.264 GB. Both include shared memory, so do not add them together. The worker exited 60.29 seconds after the last request.

The color check looks for one transition where at least 80% of pixels in each reduced frame fall into a single hue category. These synthetic clips also helped tune that check. This test cannot establish model-only accuracy or performance on real footage.

### HEVC and coverage limits

- On a two-second 3840 × 2160 HEVC clip at 24 fps, a new full-resolution PNG of frame 30 took 206.02 ms, frames 30 through 34 took 332.78 ms, the contact sheet took 189.43 ms and a full scan took 169.64 ms. Each value is the median of five runs after one warm-up. With sufficient memory the CLI processes up to two full-resolution PNGs or three thumbnails concurrently. Peak CLI footprints were 223.5 MB for consecutive PNGs and 191.2 MB for the contact sheet.
- Two portrait HEVC videos at 180 × 320 and 30 fps switched between yellow and magenta at frames 17 and 35. Both detections were exact.
- These tests did not cover an M4 with 16 GB of memory, concurrent editing software, recovery from memory pressure, long 4K clips, complex edit lists or DRM-protected video. They did not measure error rates on real performances or how long editors needed to choose a take.
