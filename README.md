# VideoTuber

**Turn two synchronized videos into a reactive video avatar in OBS Studio.**

[![Latest release](https://img.shields.io/github/v/release/fox3000foxy/VideoTuber?style=flat-square&label=release)](https://github.com/fox3000foxy/VideoTuber/releases/latest)
[![Windows build](https://github.com/fox3000foxy/VideoTuber/actions/workflows/build.yml/badge.svg)](https://github.com/fox3000foxy/VideoTuber/actions/workflows/build.yml)
[![Downloads](https://img.shields.io/github/downloads/fox3000foxy/VideoTuber/total?style=flat-square)](https://github.com/fox3000foxy/VideoTuber/releases)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64-0078D4?style=flat-square)](#installation)
[![OBS](https://img.shields.io/badge/OBS%20Studio-33.0.3-302e31?style=flat-square)](#requirements)
[![License](https://img.shields.io/badge/license-GPL--2.0--or--later-blue?style=flat-square)](LICENSE)

VideoTuber is a native C++ OBS plugin for pre-recorded, reactive video avatars. Instead of switching between two static images, it continuously plays an original video and a matching closed-mouth version. Only a configurable mouth region changes when the speaker starts or stops talking.

Everything runs locally inside OBS. No browser source, external web server, remote debugging, voice audio upload or separate FFmpeg installation is required.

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

The **VideoTuber** source and **VideoTuber - Synchronized mouth** effect filter should now be available.

## Create your own video avatar

### 1. Prepare the two videos

Use footage of yourself, your own character, or a person who has given you permission to create this avatar.

- Record or export the **original video** with the natural movements you want to loop.
- Create a **closed-mouth video** with the same motion and framing. For example, use a video editor or a lip-sync tool driven by silent audio to neutralize the mouth.
- Keep the beginning, duration, frame rate, resolution and frame sequence aligned. Do not remove individual frames from only one file.
- Choose a continuous segment whose framing stays consistent, and check that both videos loop acceptably.

The closed-mouth file can be a full-frame copy of the original or a pre-cropped mouth-only video. For a full-frame copy, use the same resolution as the original. Different dimensions are treated as a cropped patch.

### 2. Measure the mouth region

Open a representative frame of the original video in an image editor. Identify the smallest rectangle that contains the mouth throughout the clip, including head movements. Check multiple frames rather than measuring just one.

| Setting | Meaning |
| --- | --- |
| X | Left edge of the patch, in pixels |
| Y | Top edge of the patch, in pixels |
| Width | Patch width, in pixels |
| Height | Patch height, in pixels |
| Edge feather | Softness of the elliptical blending mask; increase it if a visible seam remains |
| Opening (ms) | How long it takes to fade to the original video (default: 150 ms) |
| Closing (ms) | How long it takes to fade in the closed-mouth patch (default: 200 ms) |
| Hold before closing (ms) | Time to wait after speaking stops before closing the mouth (default: 100 ms) |

Coordinates refer to the **original video's native resolution**, not the scaled OBS canvas. Leave a small margin around the mouth for smooth blending.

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

To build with locally available matching source trees, pass `-ObsSource` and `-FFmpegSource` to the build script. The GitHub Actions workflow builds the same Windows package on each push.

## Project scope

VideoTuber is an early release. It currently uses CPU video decoding and GPU texture rendering through OBS, and assumes the videos are already prepared. It is not a live face-tracking engine, a voice converter, or a tool for generating a closed-mouth video.

VideoTuber is distributed under [GPL-2.0-or-later](LICENSE), in line with its use of libobs. OBS Studio and FFmpeg are separate projects; VideoTuber is not affiliated with OBS Project or Discord.
