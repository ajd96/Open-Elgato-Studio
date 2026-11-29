#include "capture_session.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>

namespace {

bool verifyNonCaptureDevice(studio::CaptureSession& session)
{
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

bool verifySnapshot(studio::CaptureSession& session)
{
    if (const auto error = session.start({}, nullptr); !error.empty()) {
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

    std::string error;
    const auto png = studio::CaptureSession::encodePng(frame.get(), error);
    if (!error.empty()) {
        std::cerr << error << '\n';
        return false;
    }

    // PNG signature followed by IHDR length, type and the expected 1280 x 720 dimensions.
    constexpr std::array<std::uint8_t, 24> header{
        0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a,
        0x00, 0x00, 0x00, 0x0d, 'I', 'H', 'D', 'R',
        0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x02, 0xd0,
    };
    if (png.size() <= header.size() || !std::equal(header.begin(), header.end(), png.begin())) {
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
    return verifyNonCaptureDevice(session) && verifySnapshot(session) && verifySnapshot(session)
        ? 0 : 1;
}
