#include "video_devices.h"

#include <libudev.h>
#include <linux/videodev2.h>

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <memory>
#include <string_view>

namespace studio {

std::vector<VideoDevice> discoverVideoDevices()
{
    std::vector<VideoDevice> devices;
    const std::unique_ptr<udev, decltype(&udev_unref)> context(udev_new(), udev_unref);
    if (!context)
        return devices;

    const std::unique_ptr<udev_enumerate, decltype(&udev_enumerate_unref)> enumeration(
        udev_enumerate_new(context.get()), udev_enumerate_unref);
    if (!enumeration || udev_enumerate_add_match_subsystem(enumeration.get(), "video4linux") < 0
        || udev_enumerate_scan_devices(enumeration.get()) < 0)
        return devices;

    udev_list_entry* entry;
    udev_list_entry_foreach(entry, udev_enumerate_get_list_entry(enumeration.get())) {
        const std::unique_ptr<udev_device, decltype(&udev_device_unref)> device(
            udev_device_new_from_syspath(context.get(), udev_list_entry_get_name(entry)),
            udev_device_unref);
        if (!device)
            continue;
        const char* path = udev_device_get_devnode(device.get());
        if (!path)
            continue;

        const char* name = udev_device_get_sysattr_value(device.get(), "name");
        const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) {
            v4l2_capability info{};
            const int result = ioctl(fd, VIDIOC_QUERYCAP, &info);
            close(fd);
            if (result < 0)
                continue;

            const auto caps = (info.capabilities & V4L2_CAP_DEVICE_CAPS)
                ? info.device_caps : info.capabilities;
            if (!(caps & (V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_VIDEO_CAPTURE_MPLANE)))
                continue;
        } else {
            // Keep known capture endpoints visible so opening them can report permissions or contention.
            const char* caps = udev_device_get_property_value(device.get(), "ID_V4L_CAPABILITIES");
            if (!caps || std::string_view(caps).find(":capture:") == std::string_view::npos)
                continue;
        }

        devices.push_back({path, name && *name ? name : "Video capture device"});
    }

    std::ranges::sort(devices, {}, &VideoDevice::path);
    return devices;
}

} // namespace studio
