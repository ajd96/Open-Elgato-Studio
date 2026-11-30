#pragma once

#include <gst/app/gstappsink.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace studio {

struct SampleDeleter {
    void operator()(GstSample* sample) const { gst_sample_unref(sample); }
};
using Sample = std::unique_ptr<GstSample, SampleDeleter>;

struct CapsDeleter {
    void operator()(GstCaps* caps) const { gst_caps_unref(caps); }
};
using Caps = std::unique_ptr<GstCaps, CapsDeleter>;

// Prefer an advertised, moderate-bandwidth mode. Null keeps device auto-negotiation.
Caps preferredCameraCaps(GstCaps* advertised);

struct VideoMode {
    Caps caps;
    std::string description;
};
std::vector<VideoMode> discreteCameraModes(const GstCaps* advertised);

struct CaptureStatus {
    enum class Kind { started, stopped };
    Kind kind;
    std::string message;
};

class CaptureSession {
public:
    CaptureSession() = default;
    ~CaptureSession();

    CaptureSession(const CaptureSession&) = delete;
    CaptureSession& operator=(const CaptureSession&) = delete;

    // An empty device path selects the synthetic source, optionally with explicit fixture caps.
    // A null widget selects headless preview.
    std::string start(const std::string& device, void* previewWidget, GstCaps* requestedMode = nullptr);
    std::vector<VideoMode> cameraModes(const std::string& device, std::string& error) const;
    void stop();
    bool active() const { return pipeline_ != nullptr; }

    std::vector<CaptureStatus> pollStatus();
    Sample takeSnapshotFrame(std::chrono::milliseconds timeout = {});
    static std::vector<std::uint8_t> encodePng(GstSample* frame, std::string& error);

private:
    GstElement* pipeline_{};
    GstAppSink* snapshotSink_{};
    GstBus* bus_{};
};

} // namespace studio
