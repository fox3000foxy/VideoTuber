# VideoTuber

**Turn two synchronized videos into a reactive video avatar in OBS Studio.**

[![Latest release](https://img.shields.io/github/v/release/fox3000foxy/VideoTuber?style=flat-square&label=release)](https://github.com/fox3000foxy/VideoTuber/releases/latest)
[![Windows build](https://github.com/fox3000foxy/VideoTuber/actions/workflows/build.yml/badge.svg)](https://github.com/fox3000foxy/VideoTuber/actions/workflows/build.yml)
[![Downloads](https://img.shields.io/github/downloads/fox3000foxy/VideoTuber/total?style=flat-square)](https://github.com/fox3000foxy/VideoTuber/releases)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64-0078D4?style=flat-square)](#installation)
[![OBS](https://img.shields.io/badge/OBS%20Studio-33.0.3-302e31?style=flat-square)](#requirements)
[![License](https://img.shields.io/badge/license-GPL--2.0--or--later-blue?style=flat-square)](LICENSE)

VideoTuber is a native C++ OBS plugin for pre-recorded, reactive video avatars. Instead of switching between two static images, it continuously plays an original video and a matching closed-mouth version. Only a configurable mouth region changes when the speaker starts or stops talking.

During streaming, playback and compositing run locally inside OBS. No browser source, external web server, remote debugging, voice audio upload or separate FFmpeg installation is required. Optional offline mouth detection runs as a standalone helper during setup.

[**Download the Windows release**](https://github.com/fox3000foxy/VideoTuber/releases/latest)

## How it works

```mermaid
flowchart LR
    O[Original video] --> S[Shared playback clock]
    P[Closed-mouth video] --> S
    S --> M[Feathered mouth patch]
    D[Local Discord IPC] --> M
    M --> V[OBS video output]
```

- **Speaking:** the original video is displayed.
- **Not speaking:** the closed-mouth region is overlaid on the original video, with feathered edges.
- **Transitions:** opening and closing use independently configurable, eased opacity transitions confined to the mouth patch.
- Both videos continue to play on the same presentation-timestamp clock, including while the patch is hidden.
- If the source stops being rendered, playback pauses to avoid unnecessary decoding.

The output is silent, and the original frame outside the patch is preserved. VideoTuber does not synthesize mouth movements or analyze phonemes live; it switches between two pre-rendered states in response to speech activity.

## Requirements

- Windows x64
- OBS Studio **33.0.3** (the initial release is built against this version and its bundled FFmpeg libraries)
- Two locally stored, matching video files
- Discord desktop application for automatic speaking detection

Other operating systems and OBS major versions are not currently supported. The manual preview modes can be used without Discord.

## Installation

1. Download `VideoTuber-windows-x64.zip` from the [latest release](https://github.com/fox3000foxy/VideoTuber/releases/latest).
2. Close OBS.
3. Extract the included `videotuber` folder into:

   ```text
   C:\ProgramData\obs-studio\plugins\
   ```

   The final binary path should be `C:\ProgramData\obs-studio\plugins\videotuber\videotuber.dll`. Administrator permissions may be required.
4. Start OBS again.

The **VideoTuber** source and **VideoTuber - Synchronized mouth** effect filter should now be available. The Windows ZIP also includes the optional `videotuber-detect.exe` helper, which requires no separate Python installation.

## Create your own video avatar

### 1. Prepare the two videos

Use footage of yourself, your own character, or a person who has given you permission to create this avatar.

- Record or export the **original video** with the natural movements you want to loop.
- Create a **closed-mouth video** with the same motion and framing. For example, use a video editor or FaceFusion’s face editor with the lip-open ratio set to -1.0. Audio-driven lip-sync tools can also be tested, but silent audio does not guarantee closed lips.
- Keep the beginning, duration, frame rate, resolution and frame sequence aligned. Do not remove individual frames from only one file.
- Choose a continuous segment whose framing stays consistent, and check that both videos loop acceptably.

The closed-mouth file can be a full-frame copy of the original or a pre-cropped mouth-only video. For a full-frame copy, use the same resolution as the original. Different dimensions are treated as a cropped patch.

### 2. Measure the mouth region

In the OBS source/filter properties, select and **Apply** the original video. Use **Detect mouth bounds (offline)** to estimate the rectangle automatically. The standalone helper reads 15 evenly spaced frames (default), estimates lip landmarks and adds 15 px of padding on every side. A completion dialog confirms the saved values; reopen the properties panel to refresh the four coordinate fields. Detection runs outside OBS and does not add AI processing during streaming.

If the helper is not installed or the results are unsuitable, measure the mouth region manually from multiple representative frames. In either case, verify the rectangle visually throughout the clip, including head movement.

| Setting | Meaning |
| --- | --- |
| X | Left edge of the patch, in pixels |
| Y | Top edge of the patch, in pixels |
| Width | Patch width, in pixels |
| Height | Patch height, in pixels |
| Edge feather | Softness of the elliptical blending mask; increase it if a visible seam remains |
| Show mouth region (debug) | Draws a red rectangle and the ellipse boundary over the video to inspect the patch, including when speaking. Disabled by default; disable it before streaming. |
| Opening (ms) | How long it takes to fade to the original video (default: 150 ms) |
| Closing (ms) | How long it takes to fade in the closed-mouth patch (default: 200 ms) |
| Hold before closing (ms) | Time to wait after speaking stops before closing the mouth (default: 100 ms) |

Coordinates refer to the **original video's native resolution**, not the scaled OBS canvas. Leave a small margin around the mouth for smooth blending.

Enable **Show mouth region (debug)** to inspect the rectangle and the elliptical mask on the preview. The red overlay is rendered into the OBS source output and will also appear in recordings or streams while enabled. Turn the option off after checking the alignment.

Opening and closing are independent, smoothly eased opacity transitions. The hold delay helps avoid premature closure between syllables. Set all three timing controls to zero to restore immediate switching. This transition blends the patch rather than morphing the lip geometry.

### 3. Add it to OBS

Choose either of these workflows:

- **Standalone source:** Sources → **+** → **VideoTuber**. Select the original and patched videos and enter the patch rectangle. This is the simplest option.
- **Effect filter:** Add a source (for example, a color source), open its Filters panel, and add **VideoTuber - Synchronized mouth**. The filter replaces the parent source's visual output with the synchronized video pair. If you have other visual filters, place them after VideoTuber.

Use the **Closed mouth (test)** and **Original video (test)** modes to verify the alignment and blended boundary before enabling automatic detection.

### 4. Connect Discord speaking detection

1. Open the Discord desktop app and join a voice channel.
2. In Discord settings, enable **Developer Mode** under **Advanced**.
3. Right-click your user profile and voice channel, and copy their respective **User ID** and **Channel ID**.
4. Enter both values in VideoTuber's properties and select **Discord IPC (automatic)**.

The default application ID is the public Discord StreamKit Overlay application ID. It can be changed in the properties if necessary. The plugin connects to the local Discord named pipe and subscribes to speaking events for the chosen channel and user; there are no bot tokens or access tokens to enter.

If Discord is disconnected or no speaking event has been received, VideoTuber displays the closed-mouth state. It automatically reconnects to Discord. If the channel changes, update the channel ID in the plugin properties.

### Automatic mouth bounds and safeguards

The optional **Detect mouth bounds (offline)** button uses a separate Windows executable bundled with the release ZIP, not the OBS process. It samples 15 points across the video and retries up to two nearby timestamps when a sampled frame has no valid face or mouth. The helper also rejects non-finite/out-of-frame landmarks and degenerate mouth geometry.

**At least 60% of the samples must succeed** (9/15 by default). If detection fails, times out, or the original video changes while it runs, the plugin preserves the previous rectangle. It displays the outcome and writes a message to the OBS log. This is a fixed rectangle rather than motion tracking, so inspect it before streaming. Increase the sample count or padding if necessary; sampling cannot guarantee that extreme head positions were captured.

You can use the detector without OBS, too:

```powershell
videotuber-detect.exe original.mp4 --samples 15 --margin 15
```

To run the unbundled source script, install MediaPipe and OpenCV in Python and supply the official [Face Landmarker model](https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/latest/face_landmarker.task) using `--model`:

```sh
python detector/detect.py original.mp4 --model face_landmarker.task
```

The previous `scripts/detect-mouth.py` entrypoint forwards to the same maintained detector implementation.

For a faster preparation workflow, a 30 FPS closed-mouth donor can be converted to 60 FPS using FFmpeg's fps filter (frame duplication, not motion interpolation). Match the original frame count and let VideoTuber blend the fixed region at playback. This avoids per-frame landmark detection and affine warping, at the cost of less precise alignment.

## Troubleshooting

| Issue | What to check |
| --- | --- |
| Plugin does not appear | Check the installation path, OBS version, and restart OBS. |
| Videos are out of sync | Ensure their first frames represent the same instant and their duration and frame rate match. |
| Patch appears in the wrong place | Measure X, Y, Width and Height on the original video's native resolution. |
| Visible seam | Increase Edge feather, adjust the rectangle, or improve alignment of the two videos. |
| Mouth switches too abruptly | Increase Opening and Closing durations. If a blend looks ghosted, shorten them. |
| Speaking does not switch the patch | Check the Discord desktop application, active voice channel and numeric IDs. Look for `[VideoTuber] Discord IPC subscribed` in the OBS log. |

## Build from source

Open an **x64 Native Tools Command Prompt for Visual Studio** (MSVC 2022 or newer, Windows SDK, Git), then run:

```powershell
git clone https://github.com/fox3000foxy/VideoTuber.git
cd VideoTuber
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
```

The script fetches pinned OBS 33.0.3 and FFmpeg 8.0.1 headers, generates MSVC import libraries, compiles the plugin and packages the Windows release under `dist/`. It links against the OBS installation's existing runtime libraries rather than distributing them.

To also bundle the optional mouth detector, install [uv](https://docs.astral.sh/uv/) and run this **before** `scripts/build.ps1`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-detector.ps1
```

The detector build uses Python 3.12, pinned MediaPipe, OpenCV and PyInstaller dependencies, and downloads the Google Face Landmarker model with a checked SHA-256 digest. It produces `dist/videotuber-detect.exe`; the main build script includes it in the ZIP if present. The detector is substantially larger than the native DLL; you can omit it when building the plugin alone. The Windows GitHub Actions workflow packages both.


To build with locally available matching source trees, pass `-ObsSource` and `-FFmpegSource` to the build script. The GitHub Actions workflow builds the same Windows package on each push.

## Why VideoTuber exists

The original goal was to turn existing footage into a reactive avatar without running a full facial animation or lip-sync model during a stream. The avatar should retain its natural head movements, expressions and image quality, while leaving CPU and GPU resources available for OBS, games and other applications.

Rather than reconstructing an entire face or generating speech-dependent mouth movements in real time, we chose to move the expensive work offline. The runtime only needs to know whether the speaker is talking.

### From experiments to a native plugin

1. **Prepare the footage.** Crop the camera region, remove irrelevant sections and preserve the original frame rate. Avoid unnecessary restoration or upscaling.
2. **Try audio-driven lip synchronization.** [Wav2Lip](https://github.com/Rudrabha/Wav2Lip) was tested with silent audio. Silence did not consistently produce closed lips, and the generated lower face sometimes looked overly smooth.
3. **Control the mouth directly.** [FaceFusion](https://github.com/facefusion/facefusion), using its LivePortrait-based face editor, produced more convincing results with the lip-open ratio set to -1.0. This was selected for offline preparation, not as a runtime dependency.
4. **Reduce preprocessing cost.** Local CPU and GPU experiments showed that processing every frame of long recordings would be expensive. We tested cloud CUDA inference, reduced the inference rate from 60 to 30 FPS, and used [MediaPipe](https://github.com/google-ai-edge/mediapipe) facial landmarks and affine alignment to transfer the corrected mouth onto intermediate original frames. This preserved the 60 FPS output without synthesizing every frame.
5. **Prototype the overlay.** Two synchronized HTML video elements and a clipped mouth layer demonstrated the basic idea. A fixed rectangle covering the mouth across sampled frames was sufficient for the runtime overlay. Browser synchronization, visible patch edges and communicating Discord speaking state across origins complicated this approach.
6. **Remove the browser entirely.** After experimenting with Discord StreamKit speaking events and browser debugging, we moved playback and compositing into a native OBS plugin. Local Discord IPC provides speaking events, FFmpeg handles decoding, and OBS handles texture rendering. No separate browser, HTTP server, debugging connection or microphone analysis is needed.
7. **Smooth the state changes.** The first version switched the patch instantly. Version 0.2.0 introduced independently configurable opening and closing fades, plus a short hold before closing. These are inexpensive opacity transitions, not neural interpolation or geometric lip morphing.

### Offline preprocessing benchmarks

The following are observations from a 20-second development clip, not standardized hardware benchmarks. The original clip ran at 60 FPS; the cloud thread-count comparison used a 30 FPS input.

| Backend | Configuration | Observed throughput |
| --- | --- | ---: |
| FaceFusion / DirectML | Intel Iris Xe, 2 threads, 60 FPS input | ~0.27 frames/s |
| FaceFusion / CUDA | GTX 970, 1 thread, 60 FPS input | ~0.16 frames/s (early run) |
| FaceFusion / CUDA | NVIDIA L4, 1 thread, 60 FPS input | 6.18 frames/s |
| FaceFusion / CUDA | NVIDIA L4, 2 threads, 30 FPS input | 6.39 frames/s |
| FaceFusion / CUDA | NVIDIA L4, 4 threads, 30 FPS input | 9.33 frames/s |
| FaceFusion / CUDA | NVIDIA L4, 6 threads, 30 FPS input | 4.62 frames/s |
| FaceFusion / CUDA | NVIDIA L4, 8 threads, 30 FPS input | 8.97 frames/s |

The cloud measurements include startup and processing overhead; the six-thread run also included cold model downloads. They should not be interpreted as a controlled comparison of thread counts. Four threads were selected for the longer preprocessing run, which saves independently validated five-minute segments to allow resuming after interruptions.

OpenVINO was also investigated locally: the GPU provider initialized, but the tested face-editor generator failed on an unsupported operation. CUDA on the older GTX 970 required compatible ONNX Runtime and cuDNN versions. These experiments reinforced the decision to keep inference out of the OBS plugin.

### What we deliberately avoided

- Training or distributing a custom face model for each avatar.
- Real-time neural lip synchronization, face reconstruction or full-frame generation.
- Replacing the whole face when only the mouth needs to change.
- Requiring a dedicated GPU, Python environment or model downloads at streaming time.
- Depending on browser overlays, injected scripts, remote debugging or an external server.
- Building a separate GUI or bundling another copy of FFmpeg when OBS already provides the necessary infrastructure.

The trade-off is that each avatar requires two aligned videos prepared in advance. The mouth does not follow individual phonemes or the actual words being spoken. This is a deliberately simpler approach for reactive prerecorded avatars, rather than a general-purpose facial animation system.

## Project scope

VideoTuber is an early release. It currently uses CPU video decoding and GPU texture rendering through OBS, and assumes the videos are already prepared. It is not a live face-tracking engine, a voice converter, or a tool for generating a closed-mouth video.

## License

VideoTuber is distributed under [GPL-2.0-or-later](LICENSE), in line with its use of libobs.

Most of my open-source projects are MIT-licensed, so VideoTuber is a bit of an exception. I generally prefer permissive licenses, but since this is a native OBS plugin, keeping it compatible with the GPL makes sense. I built this project for the fun of open source and to give something back to the community. Having one GPL repository in a sea of MIT repositories is not a problem.

OBS Studio and FFmpeg are separate projects; VideoTuber is not affiliated with OBS Project or Discord.
