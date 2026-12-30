# TakeCheck

English · [日本語](README.ja.md)

TakeCheck is a local video review CLI for Apple Silicon Macs. Find where a subject changes direction, inspect the frames on either side of a cut, or check whether a clip follows a written prompt. Use the frame numbers in the report to inspect the evidence at full resolution.

TakeCheck runs on **macOS 15 or later** and reads SDR H.264 and HEVC video. Frame extraction and motion tracking work without a model download. The optional Qwen3.5-4B model runs locally. **Descriptions and verdict explanations are in Japanese.** The prompt parser works best with short Japanese sentences.

| What you want to do | Command | Model required |
|---|---|---|
| Find motion across a clip | `scan` | No |
| See a contact sheet with frame numbers and timestamps | `scan --track` | No |
| Save a frame at its original resolution | `frame` or `frames` | No |
| Inspect motion in a short interval | `scan --range` | No |
| Describe a frame or an action | `describe` or `analyze` | Yes |
| Check a prompt and revisit uncertain conditions | `verify --auto` | Yes |

## Build and try a sample clip

Install Apple's Command Line Tools and CMake 3.25 or later. The first configuration downloads pinned dependencies. The tests also need Node.js 22 or later, FFmpeg with libx264 and libx265, and ffprobe.

```sh
git clone https://github.com/shinshin86/takecheck.git
cd takecheck
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build --parallel 8
ctest --test-dir build --output-on-failure
./build/takecheck doctor --json
./build/takecheck info fixtures/turn.mp4 --json
./build/takecheck overview fixtures/turn.mp4 --json
```

CTest generates the sample clips and prompts under `fixtures/`. Open the image at `data.path` in the last response. The numbered clip changes from red to blue between frames 74 and 75. Compare them side by side with `diff`.

```sh
./build/takecheck diff fixtures/turn.mp4 74 75 --out ./report --json
```

For a build without tests, add `-DBUILD_TESTING=OFF` to the CMake configuration command. Skip CTest and use your own files in place of the examples. Node.js, FFmpeg and ffprobe are only needed for tests and development scripts. Add `-DTAKECHECK_AI=OFF` to omit model support entirely.

### Use TakeCheck in another project

Install the executable, model manifest and third-party notices under a directory of your choice.

```sh
cmake --install build --component TakeCheck --prefix "$PWD/build/package"
export PATH="$PWD/build/package/bin:$PATH"
takecheck doctor --json
```

Changing the working directory keeps the same per-user storage. If you installed the model in a custom location, set `TAKECHECK_HOME` to the absolute path of that storage root before switching directories.

## Extract full-resolution frames

Check that `doctor` returns `data.frame_extraction_available: true`. Frame numbers start at **0 in presentation order**. Use the number printed below any thumbnail to extract the same frame.

```sh
./build/takecheck frame fixtures/turn.mp4 121 --out ./report --json
./build/takecheck frame fixtures/turn.mp4 --time 4.84 --json
./build/takecheck frames fixtures/turn.mp4 --range 80:120 --out ./report --json
./build/takecheck keyframes fixtures/turn.mp4 --json
./build/takecheck diff fixtures/turn.mp4 74 75 --json
./build/takecheck scan fixtures/turn.mp4 --json
```

`--time` accepts seconds from the first displayed frame with up to nine decimal places. A range includes both endpoints and can span up to 240 frames. For the 25 fps sample, the first two commands select the same frame. Difference scores measure visual change. Inspect the full-resolution images before deciding whether to keep a take.

## Find motion across a clip

`scan` groups nearby patches that move together. It can track motion in people, objects and backgrounds without identifying what they are.

```sh
./build/takecheck scan scene.mp4 --json
```

`data.regions` lists up to 24 intervals in chronological order, selected by displacement and the number of matching patches. An object that moves right and then returns can produce two intervals.

| Field | Interpretation |
|---|---|
| `frames`, `interval_s` | First, fastest and last frames of the motion, and the start and end times in seconds |
| `direction` | Dominant direction relative to the background, or on screen if the background cannot be tracked |
| `screen_delta`, `relative_delta` | On-screen displacement and displacement after accounting for background translation, rotation and scale. The latter is `null` if the background estimate is unavailable. |
| `start`, `end`, `path` | First and last region centers, plus up to ten `[frame, [x, y]]` samples including the endpoints |
| `steps`, `support` | Number of tracking steps and total number of patches that agreed on the motion across those steps |

Coordinates start at the top left of the displayed image. Width and height each equal 1. Positive x points right and positive y points down. When the camera follows a subject, the subject can stay near the same screen position while moving relative to the background.

Matching uses 96 × 54 images. Small or brief movements can disappear, while ripples and shadows can register as motion. A region's center may drift as an object changes shape or becomes obscured. A track does not establish identity, and an empty array does not establish that the scene was still.

## Review a contact sheet

```sh
./build/takecheck scan fixtures/turn.mp4 --track --out ./report --json
```

Open `data.overview` to compare up to nine frames. TakeCheck measures brightness, color and background motion on every frame. Apple Vision samples face angles, body joints and hands roughly every 0.32 seconds, with wider spacing on longer clips. Initializing Vision can take extra time.

- `data.events` records head turns, hand movements and large visual changes with frame numbers and timestamps. Camera motion can contribute. Inspect the frames to confirm contact or a collision.
- `data.keyframes` lists the contact sheet frames. `data.sampled_frames` lists those processed by Vision. `data.complete` indicates whether processing finished for the planned samples. People or actions may still have gone undetected.
- With `--out`, the JSON at `data.tracking_path` contains per-frame detections in `samples`. Joints use `[x, y, confidence]` in normalized screen coordinates. Body and hand IDs reset after a tracking gap. `wrist_links` pairs bodies and hands whose wrist positions agree across samples.

Head direction requires one or two faces with stable position and angle estimates. Vision tracks up to four hands per frame. Overlap, brief gestures and motion outside the frame can obscure the action.

## Inspect a short interval

```sh
./build/takecheck scan fixtures/turn.mp4 --range 60:89 --json
```

This compares every frame in the range at reduced resolution. `data.keyframes` lists frames worth inspecting. `data.motion.vectors` reports up to four local displacements between adjacent frames. Positive `dx` points right and positive `dy` points down. `relative` gives the displacement against the background when available.

`tracks` links movements with consistent positions and directions. `abrupt_changes` lists large shifts in brightness or color. If the scene returns to a similar image within 0.25 seconds, `brief_changes` records the bounding frames, the frame of greatest change and the duration. An empty set of vectors can also mean that matching failed.

## Install the optional model

`model install` downloads about 3.40 GB from [ggml-org/Qwen3.5-4B-GGUF](https://huggingface.co/ggml-org/Qwen3.5-4B-GGUF/tree/8d43d974efc48399cb58957ad49c8b26bf5a109c) and verifies the SHA-256 digests. Skip the download if `doctor` already reports `data.model.verified` as `true`.

```sh
./build/takecheck model install --json
./build/takecheck daemon start --json
./build/takecheck daemon status --json
```

AI commands start a local worker automatically over a Unix domain socket. `daemon start` preloads the model for repeated use. The worker exits after 60 seconds without a request. To stop it sooner, run `./build/takecheck daemon stop --json`.

### Describe a frame or an action

```sh
./build/takecheck describe fixtures/turn.mp4 --time 3.0 --json
./build/takecheck describe fixtures/turn.mp4 --range 72:78 --json
```

`--time` selects the frame displayed at that instant. Use `--range` for direction or order. It shares the sampling rules of `scan --range` and selects up to five frames including both endpoints. A single brief change gets priority along with the frames around it. Several rapid changes can be missed.

`data.summary` contains the description. `data.frames` lists image paths and timestamps. Pass `frames[].frame` to `frame` to inspect the original image. One frame alone cannot establish the order or cause of an action.

On a nearly uniform, neutral background, `data.method` may be `color_track`. TakeCheck tracks up to two distinct colors and measures changes in their centers and areas. For two regions, `data.motion.color_track.regions` contains both paths. If overlap or clipping prevents tracking, TakeCheck sends the frames to the local model and reports `vision`.

## Check a clip against a prompt

Write one visible condition per sentence in a UTF-8 text file. Start with the Japanese prompt generated at `fixtures/turn.txt`. It asks for the background to change from red to blue and the yellow square to move right.

```sh
./build/takecheck verify fixtures/turn.mp4 --prompt fixtures/turn.txt --auto --out ./report --json
```

Read `data.summary` for the main action and `data.checks` for each verdict and its evidence. Open `data.artifacts.overview` for context. Use the frame numbers in `evidence[].frame` to inspect the original images.

| Verdict | How to read it |
|---|---|
| `match` | The check found evidence for the condition. |
| `mismatch` | The check found evidence that contradicts the condition. |
| `review` | The evidence is inconclusive or the condition needs human judgment. |
| `unknown` | The requested information falls outside the visual check, such as audio. |

On the red-to-blue test clip, the correct color order gives `match` and the reverse order gives `mismatch`. A subjective impression gives `review` and a question about a voice gives `unknown`. The model can mistake direction or infer events outside the frame. Check the evidence before accepting a take.

For a batch, pass a directory to `verify`. TakeCheck processes MP4 and MOV files directly in that directory in sequence. If some fail, exit code 7 still gives you the successful entries in `data.results`.

### How automatic review works

`verify --auto` tracks motion, summarizes the main action in one sentence and runs a fast check. It revisits only `review` conditions that additional visual evidence might resolve. Initial `match`, `mismatch` and `unknown` verdicts stand, including any false positives.

```sh
./build/takecheck verify scene.mp4 --prompt checks.txt --auto --json
```

`data.automation` includes four lists of condition IDs.

| Field | Conditions |
|---|---|
| `pending` | Marked for review on the first pass |
| `retried` | Examined again using frames or tracking data |
| `resolved` | Given a verdict on the second pass |
| `remaining` | Still in need of review |

`analyze --track`, `verify --fast` and `verify --auto` expose motion intervals in `data.tracking.regions`. For a simple directional claim such as a box moving right, `motion_window` can identify a pair of frames for a closer look. If the only clear motion goes the other way or the reduced images barely change, TakeCheck may keep `review` and skip another inference call. Direction alone cannot establish a match.

A second pass usually selects up to four frames around a movement. For example, it compares the state of the eyes before and after the subject closes their eyes. `checks[].initial` holds the first verdict and frame references. `rechecked_frames` lists the frames examined again. Failure to find an action in a few more images is insufficient to declare a mismatch.

Some short Japanese prompts trigger more specific checks.

- **Narrowing or widening the eyes.** Up to 22 frames from one shot show how both eyelids change. `eye_change.before` and `eye_change.after` express the opening relative to eye width. A change of subject or an obscured eye may leave the condition unresolved.
- **Gaze.** TakeCheck compares pupil positions in both eyes around a head turn. A return to a previous gaze direction also needs evidence of that initial state. Left and right refer to the screen. Eye movements without head motion can be missed.
- **Starting or stopping a walk.** With a stable background, TakeCheck tracks the hips and ankles, looking for alternating steps and at least 0.5 seconds of stillness. If the feet cannot be tracked, the verdict stays at `review`. When available, `gait.screen_hint.pivot` marks a change in the face's horizontal motion that you can inspect.
- **Lowering the body or falling.** TakeCheck inspects up to 40 consecutive frames in one shot. Face height serves as a proxy for posture and cannot measure hip or knee flexion. For a fall, the check follows the lower edge of the moving region until it stops against a stable background and examines the object and contact surface. `checks[].vertical_track` uses normalized coordinates from the top left.

If the only event is a large head turn, TakeCheck can summarize it from the subject's position and face angles. In that case `data.summary_source` is `head_pose`.

A few extra images cannot prove that something never happened or held throughout the clip. Subjective impressions and out-of-range timestamps may also stay unresolved. Look for `refinement_skip` to learn why a second pass was skipped.

When the summary and the first check use the same frames, `--auto` can send the images once and generate both responses in one model call. Only the check sees the prompt file. The worker can still process them separately, for example when memory is tight.

`--auto` can reuse a summary from `analyze --track` and checks from `verify --fast` for the same video and prompt. Use `--auto` and `--fast` separately. A long list of pending conditions can make automatic review slower than a standard `verify` run.

### Run each step separately

```sh
./build/takecheck analyze fixtures/turn.mp4 --track --json
./build/takecheck verify fixtures/turn.mp4 --prompt fixtures/turn.txt --fast --json
./build/takecheck analyze fixtures/turn.mp4 --fast --json
./build/takecheck analyze fixtures/turn.mp4 --json
./build/takecheck verify fixtures/turn.mp4 --prompt fixtures/turn.txt --out ./report --json
./build/takecheck verify fixtures/red-blue.mp4 --prompt fixtures/checks.txt --json
./build/takecheck verify fixtures/red-blue.mp4 --prompt fixtures/blue.txt --json
```

`analyze --track` describes the main action in Japanese using the contact sheet frames and motion candidates. Read `data.summary` for the description, `data.tracking.events` for measurements and `data.artifacts.overview` for the contact sheet.

`verify --fast` skips the full description and follow-up pass. `data.summary` reports measured motion. `data.checks` gives verdicts and evidence. Results can differ from standard verification. Inspect unresolved intervals with `describe --range`. Both commands share tracking results with `scan --track`. The contact sheet covers less of the action as the clip gets longer.

### Analyze the whole video

`analyze --fast` scans the video in segments of up to 30 seconds. It uses up to 12 frames per segment and summarizes the action in one sentence. `data.sampling` is `preview`. It can miss subtle gestures, brief events and distinctions between people.

Standard `analyze` uses up to 16 frames per segment of up to 10 seconds, including frames around large changes. Detailed and preview results are cached separately. Both modes send frames as separate images if more than 0.5 seconds or a large visual change separates them.

- `timeline[].lighting` and `camera` reflect brightness and apparent background motion across frames. They cannot identify the light source or camera controls.
- With a stable background and a single moving region, `timeline[].foreground.path` records the measured centers and frame numbers. For two distinct colors on a neutral background, `foreground.regions` gives both paths. Region motion informs the description. Inspect gestures and expressions with `describe --range`.
- In both modes, `data.change_candidates` lists large changes in brightness or color, including cuts, flashes and subject motion. If `observed` is `false`, the model did not see that frame.

### Verify timing and order

Standard `verify` reuses observations made without the prompt, then supplies the images needed for comparison. A condition specifying 3.0 seconds or the final frame is checked at that frame. Out-of-range times stay unresolved. When the order of actions is unclear, TakeCheck revisits the endpoints and prioritizes wide gaps between samples. A missing intermediate action alone yields `review`.

For short head-turn prompts on clips up to 10 seconds, Apple Vision measures face angles and the model checks the subject's position before and after the turn. When `evidence_source` is `head_pose`, `head_pose` records frame numbers and angles. Direction is screen-relative. The angle cannot identify what the person is looking at. Overlapping faces or a cut can prevent a reliable match.

## Storage and cleanup

| Location or option | Contents |
|---|---|
| `~/Library/Application Support/TakeCheck/` | Models, SQLite index, observations and verification JSON |
| `~/Library/Caches/TakeCheck/` | Regenerable images and frame indexes. The default limit is 5,000,000,000 bytes. Active entries can temporarily exceed it. |
| `TAKECHECK_HOME` | Overrides both locations with `support/` and `cache/` under the specified directory |
| `--out DIR` | Creates a separate directory for each export. Cache cleanup leaves these files alone. |

`analyze` and `verify` pass inference images in memory and save contact sheets and evidence images to disk. On supported file systems, exports use copy-on-write. Editing an exported image leaves the cache intact.

The worker reuses features for identical pixels in the same order, normally keeping up to 16 MiB. `--refresh` bypasses results and features from previous runs. Within one `verify --auto` run, summarization and verification can still share image processing.

```sh
./build/takecheck cache stats --json
./build/takecheck cache prune --json
```

To clear **all inactive entries** in the managed cache, run the following command.

```sh
TAKECHECK_CACHE_BYTES=0 ./build/takecheck cache prune --json
```

To remove just the model files, stop the daemon and move the `models/` folder under the support directory to the Trash. To uninstall TakeCheck, back up any JSON and images you need, then remove its dedicated storage directories and executable. Manage explicit exports separately.

## JSON output and errors

`--json` writes one JSON object on a single line to standard output. Check `error.code` and `error.recovery` on failure. Use `--refresh` if a cached result seems stale.

**Before sharing reports**, check them for absolute input and output paths and device diagnostics. The [example responses](schemas/examples/) use `/work/` paths and zeros for memory, free space and cache usage.

| Exit code | Meaning or next step |
|---|---|
| 0 | Completed successfully, including a `mismatch` verdict |
| 2 | Check arguments, range and timestamp |
| 3 | Check input permissions, file integrity, SDR format and prompt encoding |
| 4 | Install the model and check its verification status with `doctor` |
| 5 | Check Metal, available memory and input length |
| 6 | Check write permissions and free space |
| 7 | Inspect the batch results for failed videos |
| 130 | Interrupted. You can run the command again. |

## Benchmarks and limitations

```sh
./build/takecheck bench fixtures --json
./build/takecheck bench fixtures --prompt fixtures/red.txt --json
./build/takecheck daemon stop
node bench/batch.mjs build/takecheck
```

`bench` accepts a video file or a directory containing `reference.mp4`. Supply `--prompt` for AI measurements. For the batch test, use a dedicated storage location with the model installed and stop the worker before starting.

TakeCheck splits prompts at punctuation and line breaks. It relies primarily on Japanese rules for subjects, order, negation and specific times. Complex sentences and figurative language are harder to parse. `observed_frames` identifies sampled frames. `timeline[].time_uncertainty_s` records timing uncertainty from sparse sampling.

Raw background estimates use the encoded orientation on a 96 × 54 grid. Insufficient texture can prevent an estimate. For a single transition between nearly solid colors, verification also uses measurements from every frame. A conflict between a left/right claim and a tracked color region's center can trigger `review`.

## Additional tests

With the model installed, run the AI tests and verify color order and transition frame numbers on generated portrait HEVC clips.

```sh
node tests/ai.mjs build/takecheck
node tests/holdout.mjs build/takecheck
```

To validate JSON responses against the [schemas](schemas/), run the following commands.

```sh
npm install --prefix build/schema --ignore-scripts --no-audit --no-fund ajv@8.17.1
./build/takecheck model install --json > build/model.json
./build/takecheck bench fixtures --json > build/bench.json
node tests/schema.mjs build/takecheck build/schema build/model.json build/bench.json
```

## Documentation

[Local review workflow](docs/codex.md) · [Benchmark results and methodology](docs/benchmarks.md) · [Dependencies and licenses](docs/dependencies.md) · [JSON examples](schemas/examples/)
