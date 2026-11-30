#pragma once

#include <gst/gst.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace studio {

struct AudioDeviceDeleter {
    void operator()(GstDevice* device) const { gst_object_unref(device); }
};

struct AudioInput {
    std::unique_ptr<GstDevice, AudioDeviceDeleter> device;
    std::string label;
};

std::vector<AudioInput> discoverAudioInputs(std::string& error);

struct AudioMonitorUpdate {
    std::optional<double> peakDbfs;
    std::string error;
};

class AudioMonitor {
public:
    AudioMonitor() = default;
    ~AudioMonitor();

    AudioMonitor(const AudioMonitor&) = delete;
    AudioMonitor& operator=(const AudioMonitor&) = delete;

    std::string start(const AudioInput& input, double gain, bool muted);
    void stop();
    void setMonitor(double gain, bool muted);
    AudioMonitorUpdate poll();

    static constexpr double meterFloor = -60.0;

private:
    GstElement* pipeline_{};
    GstElement* monitorGain_{};
    GstBus* bus_{};
    std::chrono::steady_clock::time_point lastLevel_;
};

} // namespace studio
