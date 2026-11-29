#include "capture_session.h"

#include <gst/video/video.h>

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

std::string previewDescription(GstAppSink* sink)
{
    GstPad* pad = gst_element_get_static_pad(GST_ELEMENT(sink), "sink");
    GstCaps* caps = gst_pad_get_current_caps(pad);
    gst_object_unref(pad);
    if (!caps)
        return "Preview running.";

    GstVideoInfo info;
    const bool valid = gst_video_info_from_caps(&info, caps);
    gst_caps_unref(caps);
    if (!valid)
        return "Preview running.";

    auto description = "Preview running at " + std::to_string(info.width)
        + " × " + std::to_string(info.height);
    if (info.fps_n > 0) {
        description += " · " + std::to_string(info.fps_n);
        if (info.fps_d > 1)
            description += "/" + std::to_string(info.fps_d);
        description += " fps";
    }
    return description;
}

} // namespace

CaptureSession::~CaptureSession()
{
    stop();
}

std::string CaptureSession::start(const std::string& device, void* previewWidget)
{
    stop();

    const std::string source = device.empty()
        ? "videotestsrc is-live=true pattern=smpte ! "
          "video/x-raw,format=I420,width=1280,height=720,framerate=30/1"
        : "v4l2src name=camera ! decodebin ! video/x-raw";
    const std::string preview = previewWidget
        ? "videoconvert ! glupload ! glcolorconvert ! video/x-raw(memory:GLMemory),format=RGBA ! "
          "qml6glsink name=preview sync=false"
        : "fakesink name=preview sync=false";

    GError* error = nullptr;
    pipeline_ = gst_parse_launch((source + " ! tee name=video "
        "video. ! queue max-size-buffers=1 max-size-bytes=0 max-size-time=0 leaky=downstream ! "
        + preview + " "
        "video. ! queue max-size-buffers=1 max-size-bytes=0 max-size-time=0 leaky=downstream ! "
        "appsink name=snapshot max-buffers=1 drop=true sync=false enable-last-sample=false")
        .c_str(), &error);

    if (error || !pipeline_) {
        auto message = errorMessage(error, "Could not create the capture pipeline.");
        stop();
        return message;
    }

    if (!device.empty()) {
        GstElement* camera = gst_bin_get_by_name(GST_BIN(pipeline_), "camera");
        g_object_set(camera, "device", device.c_str(), nullptr);
        gst_object_unref(camera);
    }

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

    snapshotSink_ = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(pipeline_), "snapshot"));
    bus_ = gst_element_get_bus(pipeline_);
    if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        const auto statuses = pollStatus();
        stop();
        if (!statuses.empty() && statuses.back().kind == CaptureStatus::Kind::stopped)
            return statuses.back().message;
        return "The capture pipeline could not start.";
    }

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
            GError* error = nullptr;
            if (type == GST_MESSAGE_ERROR)
                gst_message_parse_error(message, &error, nullptr);
            statuses.push_back({CaptureStatus::Kind::stopped,
                                errorMessage(error, "The video source stopped sending frames.")});
            gst_message_unref(message);
            stop();
            break;
        }
        if (GST_MESSAGE_SRC(message) == GST_OBJECT(pipeline_)) {
            GstState state;
            gst_message_parse_state_changed(message, nullptr, &state, nullptr);
            if (state == GST_STATE_PLAYING)
                statuses.push_back({CaptureStatus::Kind::started, previewDescription(snapshotSink_)});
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
