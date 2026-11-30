#include "capture_session.h"

#include <gst/video/video.h>

#include <set>
#include <string_view>
#include <utility>

namespace studio {
namespace {

std::string errorMessage(GError* error, const char* fallback)
{
    if (!error)
        return fallback;
    std::string message = error->message;
    g_error_free(error);
    return message;
}

std::string pipelineError(GstMessage* message)
{
    GError* error = nullptr;
    gchar* details = nullptr;
    gst_message_parse_error(message, &error, &details);

    auto description = errorMessage(error, "The capture pipeline failed.");
    const std::string_view debug = details ? details : "";
    if (debug.find("reason not-negotiated") != std::string_view::npos)
        description += " Video format negotiation failed (not-negotiated).";
    else if (debug.find("reason not-linked") != std::string_view::npos)
        description += " The video stream could not connect to the preview (not-linked).";
    g_free(details);
    return description;
}

std::string describeMode(const GstStructure* format)
{
    int width, height;
    if (!gst_structure_get_int(format, "width", &width)
        || !gst_structure_get_int(format, "height", &height))
        return {};

    auto description = std::to_string(width) + " × " + std::to_string(height);
    int numerator, denominator;
    if (gst_structure_get_fraction(format, "framerate", &numerator, &denominator)
        && numerator > 0) {
        description += " · " + std::to_string(numerator);
        if (denominator != 1)
            description += "/" + std::to_string(denominator);
        description += " fps";
    }
    if (const auto* pixelFormat = gst_structure_get_string(format, "format"))
        description += " · " + std::string(pixelFormat);
    else if (gst_structure_has_name(format, "image/jpeg"))
        description += " · MJPEG";
    else if (!gst_structure_has_name(format, "video/x-raw"))
        description += " · " + std::string(gst_structure_get_name(format));

    return description;
}

Caps cameraCaps(GstElement* camera)
{
    GstPad* output = gst_element_get_static_pad(camera, "src");
    Caps advertised(gst_pad_query_caps(output, nullptr));
    gst_object_unref(output);
    return advertised;
}

std::string previewDescription(GstElement* pipeline, GstAppSink* snapshotSink)
{
    GstElement* camera = gst_bin_get_by_name(GST_BIN(pipeline), "camera");
    GstPad* pad = camera ? gst_element_get_static_pad(camera, "src")
                         : gst_element_get_static_pad(GST_ELEMENT(snapshotSink), "sink");
    const Caps negotiated(gst_pad_get_current_caps(pad));
    gst_object_unref(pad);
    if (camera)
        gst_object_unref(camera);

    if (negotiated && gst_caps_is_fixed(negotiated.get())) {
        const auto mode = describeMode(gst_caps_get_structure(negotiated.get(), 0));
        if (!mode.empty())
            return "Preview running at " + mode;
    }
    return "Preview running.";
}

} // namespace

Caps preferredCameraCaps(GstCaps* advertised)
{
    if (!advertised || gst_caps_is_any(advertised))
        return {};

    // Try common USB camera modes before letting an unconstrained source choose a
    // higher-data-rate format. Prefer ordinary system-memory raw video at each size.
    const Caps preferences(gst_caps_from_string(
        "video/x-raw,format=(string){NV12,YUY2,UYVY,I420},width=1280,height=720,framerate=30/1;"
        "image/jpeg,width=1280,height=720,framerate=30/1;"
        "video/x-raw,format=(string){NV12,YUY2,UYVY,I420},width=1920,height=1080,framerate=30/1;"
        "image/jpeg,width=1920,height=1080,framerate=30/1;"
        "video/x-raw,format=(string){NV12,YUY2,UYVY,I420},width=640,height=480,framerate=30/1;"
        "image/jpeg,width=640,height=480,framerate=30/1"));
    Caps supported(gst_caps_intersect_full(preferences.get(), advertised, GST_CAPS_INTERSECT_FIRST));
    if (gst_caps_is_empty(supported.get()))
        return {};

    return Caps(gst_caps_fixate(gst_caps_truncate(supported.release())));
}

std::vector<VideoMode> discreteCameraModes(const GstCaps* advertised)
{
    std::vector<VideoMode> modes;
    if (!advertised || gst_caps_is_any(advertised))
        return modes;

    const Caps normalized(gst_caps_normalize(gst_caps_copy(advertised)));
    std::set<std::string> seen;
    for (guint index = 0; index < gst_caps_get_size(normalized.get()); ++index) {
        const auto* features = gst_caps_get_features(normalized.get(), index);
        if (!gst_caps_features_is_equal(features, GST_CAPS_FEATURES_MEMORY_SYSTEM_MEMORY))
            continue;

        const auto* candidate = gst_caps_get_structure(normalized.get(), index);
        const bool raw = gst_structure_has_name(candidate, "video/x-raw");
        if (!raw && !gst_structure_has_name(candidate, "image/jpeg"))
            continue;

        const auto* pixelFormat = raw ? gst_structure_get_string(candidate, "format") : nullptr;
        if (raw && (!pixelFormat || gst_video_format_from_string(pixelFormat) == GST_VIDEO_FORMAT_UNKNOWN))
            continue;

        int width, height, numerator, denominator;
        if (!gst_structure_get_int(candidate, "width", &width) || width <= 0
            || !gst_structure_get_int(candidate, "height", &height) || height <= 0
            || !gst_structure_get_fraction(candidate, "framerate", &numerator, &denominator)
            || numerator <= 0 || denominator <= 0)
            continue;

        Caps selection(gst_caps_new_simple(gst_structure_get_name(candidate),
            "width", G_TYPE_INT, width, "height", G_TYPE_INT, height,
            "framerate", GST_TYPE_FRACTION, numerator, denominator, nullptr));
        if (raw)
            gst_caps_set_simple(selection.get(), "format", G_TYPE_STRING, pixelFormat, nullptr);

        auto description = describeMode(gst_caps_get_structure(selection.get(), 0));
        if (seen.insert(description).second)
            modes.push_back({std::move(selection), std::move(description)});
    }
    return modes;
}

CaptureSession::~CaptureSession()
{
    stop();
}

std::vector<VideoMode> CaptureSession::cameraModes(const std::string& device, std::string& error) const
{
    error.clear();
    if (device.empty() || active())
        return {};

    GstElement* probe = gst_pipeline_new(nullptr);
    GstElement* camera = gst_element_factory_make("v4l2src", nullptr);
    if (!camera) {
        gst_object_unref(probe);
        error = "GStreamer v4l2src is unavailable.";
        return {};
    }
    g_object_set(camera, "device", device.c_str(), nullptr);
    gst_bin_add(GST_BIN(probe), camera);

    std::vector<VideoMode> modes;
    if (gst_element_set_state(probe, GST_STATE_READY) == GST_STATE_CHANGE_FAILURE) {
        GstBus* bus = gst_element_get_bus(probe);
        GstMessage* message = gst_bus_pop_filtered(bus, GST_MESSAGE_ERROR);
        error = message ? pipelineError(message) : "Could not read the device video modes.";
        if (message)
            gst_message_unref(message);
        gst_object_unref(bus);
    } else {
        const auto advertised = cameraCaps(camera);
        modes = discreteCameraModes(advertised.get());
    }
    gst_element_set_state(probe, GST_STATE_NULL);
    gst_object_unref(probe);
    return modes;
}

std::string CaptureSession::start(const std::string& device, void* previewWidget, GstCaps* requestedMode)
{
    stop();

    const std::string source = device.empty()
        ? "videotestsrc is-live=true pattern=smpte ! capsfilter name=capture_mode"
        : "v4l2src name=camera ! capsfilter name=capture_mode ! "
          "decodebin force-sw-decoders=true ! video/x-raw";
    std::string preview = "fakesink name=preview sync=false";
    if (previewWidget) {
        const bool cpuConversion = g_strcmp0(g_getenv("OPEN_ELGATO_STUDIO_CPU_PREVIEW"), "1") == 0;
        // Pass uploadable formats through videoconvert. Qt can render NV12 and YV12
        // textures directly, and glcolorconvert handles formats Qt cannot consume.
        const std::string conversion = cpuConversion
            ? "videoconvert ! video/x-raw,format=RGBA ! glupload ! "
              "video/x-raw(memory:GLMemory),format=RGBA,texture-target=2D ! "
            : "videoconvert ! glupload ! glcolorconvert ! "
              "video/x-raw(memory:GLMemory),format=(string){RGBA,NV12,YV12},texture-target=2D ! ";
        preview = conversion +
            "qml6glsink name=preview sync=false enable-last-sample=false";
    }

    // The snapshot sink already keeps just the newest sample. It can accept frames
    // directly from the tee without keeping a second queue of capture buffers alive.
    GError* error = nullptr;
    pipeline_ = gst_parse_launch((source + " ! tee name=video "
        "video. ! queue max-size-buffers=1 max-size-bytes=0 max-size-time=0 leaky=downstream ! "
        + preview + " "
        "video. ! appsink name=snapshot max-buffers=1 drop=true sync=false async=false "
        "enable-last-sample=false wait-on-eos=false")
        .c_str(), &error);

    if (error || !pipeline_) {
        auto message = errorMessage(error, "Could not create the capture pipeline.");
        stop();
        return message;
    }

    Caps automaticMode;
    if (device.empty()) {
        if (!requestedMode)
            automaticMode.reset(gst_caps_from_string(
                "video/x-raw,format=I420,width=1280,height=720,framerate=30/1"));
    } else {
        GstElement* camera = gst_bin_get_by_name(GST_BIN(pipeline_), "camera");
        g_object_set(camera, "device", device.c_str(), nullptr);
        gst_object_unref(camera);
    }

    snapshotSink_ = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(pipeline_), "snapshot"));
    bus_ = gst_element_get_bus(pipeline_);

    if (previewWidget) {
        GstElement* sink = gst_bin_get_by_name(GST_BIN(pipeline_), "preview");
        g_object_set(sink, "widget", previewWidget, nullptr);
        // Let the QML sink publish Qt's GL display context before glupload starts.
        const auto ready = gst_element_set_state(sink, GST_STATE_READY);
        gst_object_unref(sink);
        if (ready == GST_STATE_CHANGE_FAILURE) {
            stop();
            return "The Qt Quick GStreamer OpenGL sink could not initialize.";
        }
    }

    const auto startupError = [this](const char* fallback) -> std::string {
        const auto statuses = pollStatus();
        stop();
        if (!statuses.empty() && statuses.back().kind == CaptureStatus::Kind::stopped)
            return statuses.back().message;
        return fallback;
    };

    if (!device.empty()) {
        if (gst_element_set_state(pipeline_, GST_STATE_READY) == GST_STATE_CHANGE_FAILURE)
            return startupError("Could not open the video capture device.");

        GstElement* camera = gst_bin_get_by_name(GST_BIN(pipeline_), "camera");
        const auto advertised = cameraCaps(camera);
        gst_object_unref(camera);

        if (requestedMode && (!advertised || gst_caps_is_any(advertised.get())
            || !gst_caps_can_intersect(requestedMode, advertised.get()))) {
            stop();
            return "The selected video mode is no longer available. Refresh the device list or choose Auto.";
        }

        if (!requestedMode)
            automaticMode = preferredCameraCaps(advertised.get());
    }
    if (GstCaps* mode = requestedMode ? requestedMode : automaticMode.get()) {
        GstElement* filter = gst_bin_get_by_name(GST_BIN(pipeline_), "capture_mode");
        g_object_set(filter, "caps", mode, nullptr);
        gst_object_unref(filter);
    }

    if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE)
        return startupError("The capture pipeline could not start.");

    return {};
}

void CaptureSession::stop()
{
    if (!pipeline_)
        return;

    gst_element_set_state(pipeline_, GST_STATE_NULL);
    if (snapshotSink_)
        gst_object_unref(std::exchange(snapshotSink_, nullptr));
    if (bus_)
        gst_object_unref(std::exchange(bus_, nullptr));
    gst_object_unref(std::exchange(pipeline_, nullptr));
}

std::vector<CaptureStatus> CaptureSession::pollStatus()
{
    std::vector<CaptureStatus> statuses;
    if (!bus_)
        return statuses;

    constexpr auto types = static_cast<GstMessageType>(
        GST_MESSAGE_STATE_CHANGED | GST_MESSAGE_ERROR | GST_MESSAGE_EOS);
    while (GstMessage* message = gst_bus_pop_filtered(bus_, types)) {
        const auto type = GST_MESSAGE_TYPE(message);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            statuses.push_back({CaptureStatus::Kind::stopped, type == GST_MESSAGE_ERROR
                ? pipelineError(message) : "The video source stopped sending frames."});
            gst_message_unref(message);
            stop();
            break;
        }
        if (GST_MESSAGE_SRC(message) == GST_OBJECT(pipeline_)) {
            GstState state;
            gst_message_parse_state_changed(message, nullptr, &state, nullptr);
            if (state == GST_STATE_PLAYING)
                statuses.push_back({CaptureStatus::Kind::started, previewDescription(pipeline_, snapshotSink_)});
        }
        gst_message_unref(message);
    }
    return statuses;
}

Sample CaptureSession::takeSnapshotFrame(std::chrono::milliseconds timeout)
{
    if (!snapshotSink_)
        return {};

    return Sample(gst_app_sink_try_pull_sample(snapshotSink_, timeout.count() * GST_MSECOND));
}

std::vector<std::uint8_t> CaptureSession::encodePng(GstSample* frame, std::string& error)
{
    error.clear();
    GstCaps* caps = gst_caps_new_empty_simple("image/png");
    GError* conversionError = nullptr;
    Sample png(gst_video_convert_sample(frame, caps, 2 * GST_SECOND, &conversionError));
    gst_caps_unref(caps);
    if (!png || conversionError) {
        error = errorMessage(conversionError, "Could not encode the snapshot as PNG.");
        return {};
    }

    GstBuffer* buffer = gst_sample_get_buffer(png.get());
    GstMapInfo mapping;
    if (!buffer || !gst_buffer_map(buffer, &mapping, GST_MAP_READ)) {
        error = "Could not read the encoded PNG.";
        return {};
    }

    const std::vector<std::uint8_t> bytes(mapping.data, mapping.data + mapping.size);
    gst_buffer_unmap(buffer, &mapping);
    return bytes;
}

} // namespace studio
