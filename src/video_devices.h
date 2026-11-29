#pragma once

#include <string>
#include <vector>

namespace studio {

struct VideoDevice {
    std::string path;
    std::string label;
};

std::vector<VideoDevice> discoverVideoDevices();

} // namespace studio
