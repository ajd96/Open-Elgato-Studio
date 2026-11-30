#include "capture_session.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>

namespace {

bool verifyCameraMode(const char* advertised, const char* expected)
{
    const studio::Caps modes(gst_caps_from_string(advertised));
    const auto selected = studio::preferredCameraCaps(modes.get());
    if (!expected && !selected)
        return true;
    if (expected && selected) {
        const studio::Caps expectedMode(gst_caps_from_string(expected));
        if (gst_caps_is_fixed(selected.get()) && gst_caps_is_equal(selected.get(), expectedMode.get()))
            return true;
    }
    std::cerr << "Unexpected preview mode for " << advertised << '\n';
    return false;
}

bool verifyNonCaptureDevice(studio::CaptureSession& session)
{
    std::string probeError;
    if (!session.cameraModes("/dev/null", probeError).empty() || probeError.empty() || session.active()) {
        std::cerr << "The mode probe did not reject a non-capture device cleanly.\n";
        return false;
    }

    const auto error = session.start("/dev/null", nullptr);
    if (!error.empty() && !session.active())
        return true;

    if (!session.takeSnapshotFrame(std::chrono::seconds(2))) {
        for (const auto& status : session.pollStatus()) {
            if (status.kind == studio::CaptureStatus::Kind::stopped && !session.active())
                return true;
        }
    }

    std::cerr << "A non-capture device did not fail cleanly.\n";
    return false;
}

bool verifyManualCameraModes()
{
    const studio::Caps advertised(gst_caps_from_string(
        "video/x-raw,format=(string){YUY2,NV12},width=1280,height=720,"
        "framerate=(fraction){30/1,60000/1001,0/1};"
        "video/x-raw,format=YUY2,width=1280,height=720,framerate=30/1,colorimetry=bt709;"
        "image/jpeg,width=1920,height=1080,framerate=30/1;"
        "video/x-raw,format=YUY2,width=(int)[640,1920],height=1080,framerate=30/1;"
        "video/x-raw(memory:DMABuf),format=NV12,width=1280,height=720,framerate=30/1;"
        "video/x-h264,width=1920,height=1080,framerate=60/1"));
    const auto modes = studio::discreteCameraModes(advertised.get());
    if (modes.size() != 5) {
        std::cerr << "Expected four unique discrete raw modes and one MJPEG mode.\n";
        return false;
    }
    const studio::Caps fractional(gst_caps_from_string(
        "video/x-raw,format=YUY2,width=1280,height=720,framerate=60000/1001"));
    const auto hasFractional = std::ranges::any_of(modes, [&](const studio::VideoMode& mode) {
        return gst_caps_is_equal(mode.caps.get(), fractional.get())
            && mode.description == "1280 × 720 · 60000/1001 fps · YUY2";
    });
    const auto hasJpeg = std::ranges::any_of(modes, [](const studio::VideoMode& mode) {
        return mode.description == "1920 × 1080 · 30 fps · MJPEG";
    });
    const auto validCaps = std::ranges::all_of(modes, [&](const studio::VideoMode& mode) {
        return gst_caps_is_fixed(mode.caps.get())
            && gst_caps_can_intersect(mode.caps.get(), advertised.get());
    });
    if (!hasFractional || !hasJpeg || !validCaps)
        std::cerr << "Manual mode selection lost format, frame rate, or driver compatibility.\n";
    return hasFractional && hasJpeg && validCaps;
}

bool verifySnapshot(studio::CaptureSession& session, GstCaps* requestedMode = nullptr,
                    int expectedWidth = 1280, int expectedHeight = 720)
{
    if (const auto error = session.start({}, nullptr, requestedMode); !error.empty()) {
        std::cerr << "Starting synthetic capture: " << error << '\n';
        return false;
    }

    const auto frame = session.takeSnapshotFrame(std::chrono::seconds(5));
    if (!frame) {
        std::cerr << "Synthetic capture did not produce a frame.\n";
        for (const auto& status : session.pollStatus())
            std::cerr << status.message << '\n';
        return false;
    }
    if (requestedMode && !gst_caps_is_subset(gst_sample_get_caps(frame.get()), requestedMode)) {
        std::cerr << "Snapshot frame did not retain the requested input mode.\n";
        return false;
    }

    std::string error;
    const auto png = studio::CaptureSession::encodePng(frame.get(), error);
    if (!error.empty()) {
        std::cerr << error << '\n';
        return false;
    }

    // PNG signature and IHDR chunk, followed by two big-endian dimensions.
    constexpr std::array<std::uint8_t, 16> header{
        0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a,
        0x00, 0x00, 0x00, 0x0d, 'I', 'H', 'D', 'R',
    };
    const auto readDimension = [&png](std::size_t offset) {
        std::uint32_t value = 0;
        for (std::size_t index = offset; index < offset + 4; ++index)
            value = (value << 8) | png[index];
        return value;
    };
    if (png.size() < header.size() + 8 || !std::equal(header.begin(), header.end(), png.begin())
        || readDimension(16) != static_cast<std::uint32_t>(expectedWidth)
        || readDimension(20) != static_cast<std::uint32_t>(expectedHeight)) {
        std::cerr << "Snapshot did not have the expected PNG signature and dimensions.\n";
        return false;
    }

    session.stop();
    if (session.active() || session.takeSnapshotFrame()) {
        std::cerr << "Stopped capture still exposes a frame.\n";
        return false;
    }
    return true;
}

} // namespace

int main()
{
    gst_init(nullptr, nullptr);
    studio::CaptureSession session;
    const bool rawCamera = verifyCameraMode(
        "video/x-raw,format=UYVY,width=1920,height=1080,framerate=60/1;"
        "video/x-raw,format=YUY2,width=1280,height=720,framerate=(fraction){60/1,30/1}",
        "video/x-raw,format=YUY2,width=1280,height=720,framerate=30/1");
    const bool jpegCamera = verifyCameraMode(
        "image/jpeg,width=1920,height=1080,framerate=30/1",
        "image/jpeg,width=1920,height=1080,framerate=30/1");
    const bool otherCamera = verifyCameraMode("video/x-h264,width=1920,height=1080,framerate=60/1", nullptr);
    const studio::Caps highRateFixture(gst_caps_from_string(
        "video/x-raw,format=YUY2,width=1920,height=1080,framerate=60/1"));
    return rawCamera && jpegCamera && otherCamera && verifyManualCameraModes()
        && verifyNonCaptureDevice(session) && verifySnapshot(session)
        && verifySnapshot(session, highRateFixture.get(), 1920, 1080) && verifySnapshot(session)
        ? 0 : 1;
}
