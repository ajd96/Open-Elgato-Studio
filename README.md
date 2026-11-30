# Open Elgato Studio

An independent Linux desktop application for Elgato capture and presentation workflows.
See the [architecture and milestone plan](docs/elgato-studio-linux-architecture.md).

The Milestone 1 build lists V4L2 capture endpoints, previews one source at a time,
saves PNG snapshots, and monitors a selected PipeWire audio input. A synthetic test
pattern lets you exercise video preview without a device.
Auto preview prefers an advertised 720p30 mode when available. The **Video mode** menu
also lists discrete raw and MJPEG modes advertised by the selected device. Stop preview
before changing modes. MP4 recording and recovery are pending Milestone 1 work.

## Build on Ubuntu 24.04 LTS

Use a logged-in desktop session with working OpenGL for the preview. Install the development
packages, Qt Quick modules and GStreamer runtime plug-ins.

```sh
sudo apt update
sudo apt install build-essential cmake ninja-build pkg-config libudev-dev \
  qt6-base-dev qt6-declarative-dev qt6-wayland \
  qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
  qml6-module-qtquick-templates qml6-module-qtquick-window qml6-module-qtqml-workerscript \
  libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-tools \
  gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-gl gstreamer1.0-qt6 \
  gstreamer1.0-pipewire pipewire wireplumber
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
ctest --test-dir build --output-on-failure
./build/open-elgato-studio
```

If startup reports a missing GStreamer element, check `qml6glsink`, `glupload`,
`glcolorconvert`, `v4l2src` and `pngenc` with `gst-inspect-1.0 ELEMENT`.

## Local hardware smoke check

1. Start preview with **Synthetic test pattern**. Confirm that the image appears and that the
   status shows 1280 × 720 at 30 fps.
2. Select **Save PNG**, then **Open media folder**. Open the snapshot and verify it shows the
   pattern at 1280 × 720. The default destination is the **Open Elgato Studio** directory
   under your system Videos directory.
3. Stop preview and connect the Facecam. Select **Refresh**, choose its capture endpoint
   and start with **Auto**. Confirm that preview and snapshot still work. If capture fails,
   check session access to the video node and release the device in any other application.
4. Stop preview and choose two advertised modes, one at a time. Check that the resolution,
   frame rate and input format in the status match each selection. Try a snapshot in one mode.
   If a mode fails to start, select **Auto** and verify that preview still works.
5. Unplug the Facecam during preview. Confirm capture stops, then reconnect, refresh the
   list, reselect the camera and start preview again. Record the device model, revision,
   negotiated dimensions and frame rate when reporting results.

Capture-card qualification is tracked separately and requires access to a physical UVC capture card.

### 1080p60 preview check

Choose the same 1920 × 1080 at 60 fps mode and pixel format when comparing builds.
Check motion in preview and save a PNG during the same run. If artifacts persist,
compare with CPU color conversion for a single launch.

```sh
OPEN_ELGATO_STUDIO_CPU_PREVIEW=1 ./build/open-elgato-studio
```

When reporting the result, include the input format shown in the status, whether the
issue looks like stutter or image corruption, and whether it appears in the PNG or
only in live preview.

### Audio smoke check

1. Use a logged-in PipeWire desktop session. Choose a microphone or virtual source from
   **Audio input**, then start either Facecam or synthetic video preview. **Video only**
   is the default and leaves audio input closed. **Refresh** updates the source lists and
   returns the audio selection to **Video only**.
2. Speak into the selected microphone or feed the virtual source. Confirm the input meter
   responds while playback is muted. With headphones connected, choose **Unmute monitor**
   and adjust **Monitor volume**. The gain and mute controls affect local playback while the
   meter continues to show the input peak in dBFS.
3. Select **Video only** while preview is running. Confirm audio playback stops and video
   preview stays live. Stop preview and confirm monitoring stops as well.

If the camera is listed but preview fails, run the app from a terminal to capture the
GStreamer error and V4L2 format negotiation details.

```sh
GST_DEBUG_NO_COLOR=1 GST_DEBUG='2,v4l2*:5' ./build/open-elgato-studio 2>facecam-preview.log
```

Start the camera preview, close the app, and check the final error lines in `facecam-preview.log`.
If reporting the failure, include the on-screen message and the relevant error lines. Remove
any serial numbers, usernames or private paths from the log excerpt before sharing it.

## Headless build

With the C++ compiler, CMake, Ninja, pkg-config, libudev and GStreamer development packages
installed, the same synthetic source and PNG conversion can be checked without Qt or a display.
The test uses the GStreamer base and good runtime plug-ins.

```sh
cmake -S . -B build-headless -G Ninja -DSTUDIO_BUILD_DESKTOP=OFF
cmake --build build-headless
ctest --test-dir build-headless --output-on-failure
```
