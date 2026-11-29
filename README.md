# Open Elgato Studio

An independent Linux desktop application for Elgato capture and presentation workflows.
See the [architecture and milestone plan](docs/elgato-studio-linux-architecture.md).

The first Milestone 1 build lists V4L2 capture endpoints, previews one source at a time
and saves PNG snapshots. A synthetic test pattern lets you exercise the workflow without a device.
Preview selects an advertised 30 fps mode where available, starting with 720p for USB cameras.
Audio monitoring, manual mode selection,
MP4 recording and recovery are pending Milestone 1 work.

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
  gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-gl gstreamer1.0-qt6
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
ctest --test-dir build --output-on-failure
./build/open-elgato-studio
```

If startup reports a missing GStreamer element, check `qml6glsink`, `glupload`,
`v4l2src` and `pngenc` with `gst-inspect-1.0 ELEMENT`.

## Local hardware smoke check

1. Start preview with **Synthetic test pattern**. Confirm that the image appears and that the
   status shows 1280 × 720 at 30 fps.
2. Select **Save PNG**, then **Open media folder**. Open the snapshot and verify it shows the
   pattern at 1280 × 720. The default destination is the **Open Elgato Studio** directory
   under your system Videos directory.
3. Stop preview and connect a Facecam or a UVC capture card with an active HDMI input.
   Select **Refresh**, choose its capture endpoint, and try preview and snapshot again.
   If capture fails, check that the session can open the video node and that another
   application has released it.
4. Unplug the device during preview and check whether the application reports that capture
   stopped. Reconnect, refresh the list and start preview again. Record the device model,
   revision, negotiated dimensions and frame rate when reporting results.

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
