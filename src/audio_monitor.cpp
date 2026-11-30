#include "audio_monitor.h"

#include <algorithm>
#include <utility>

namespace studio {
namespace {

std::optional<double> readPeak(const GstStructure* message)
{
    if (!message || !gst_structure_has_name(message, "level"))
        return std::nullopt;

    // The level element posts per-channel peaks as a GValueArray.
    const GValue* peak = gst_structure_get_value(message, "peak");
    if (!peak || !G_VALUE_HOLDS(peak, g_type_from_name("GValueArray")))
        return std::nullopt;

    const auto* channels = static_cast<const GValueArray*>(g_value_get_boxed(peak));
    if (!channels || channels->n_values == 0)
        return std::nullopt;

    double highest = AudioMonitor::meterFloor;
    for (guint index = 0; index < channels->n_values; ++index) {
        const GValue& value = channels->values[index];
        if (G_VALUE_HOLDS_DOUBLE(&value))
            highest = std::max(highest, g_value_get_double(&value));
    }
    return std::min(highest, 0.0);
}

std::string consumeError(GError* error, const char* fallback)
{
    if (!error)
        return fallback;
    std::string message = error->message;
    g_error_free(error);
    return message;
}

} // namespace

std::vector<AudioInput> discoverAudioInputs(std::string& error)
{
    error.clear();
    GstDeviceProvider* provider = gst_device_provider_factory_get_by_name("pipewiredeviceprovider");
    if (!provider) {
        error = "Install the GStreamer PipeWire plug-in to select an audio input.";
        return {};
    }
    // Use a started provider so the device snapshot owns valid device references.
    // PipeWire's one-shot probe can release them when it disconnects from the core.
    if (!gst_device_provider_start(provider)) {
        gst_object_unref(provider);
        error = "Could not connect to the desktop PipeWire audio session.";
        return {};
    }

    std::vector<AudioInput> inputs;
    GList* devices = gst_device_provider_get_devices(provider);
    for (const GList* entry = devices; entry; entry = entry->next) {
        auto* device = GST_DEVICE(entry->data);
        if (!gst_device_has_classes(device, "Audio/Source"))
            continue;

        gchar* label = gst_device_get_display_name(device);
        inputs.push_back({std::unique_ptr<GstDevice, AudioDeviceDeleter>(GST_DEVICE(gst_object_ref(device))),
                          label && *label ? label : "PipeWire audio input"});
        g_free(label);
    }

    g_list_free_full(devices, gst_object_unref);
    gst_device_provider_stop(provider);
    gst_object_unref(provider);
    std::ranges::stable_sort(inputs, {}, &AudioInput::label);
    if (inputs.empty())
        error = "No PipeWire audio inputs found. Check that the desktop audio session is running.";
    return inputs;
}

AudioMonitor::~AudioMonitor()
{
    stop();
}

std::string AudioMonitor::start(const AudioInput& input, double gain, bool muted)
{
    stop();

    // Keep the input meter ahead of the playback volume and isolate the sink with a
    // bounded queue. A slow output can drop monitor buffers without stopping the meter.
    GError* error = nullptr;
    pipeline_ = gst_parse_launch(
        "audioconvert name=conversion ! audioresample ! "
        "audio/x-raw,format=F32LE,rate=48000,channels=2 ! level interval=50000000 ! "
        "queue leaky=downstream max-size-time=200000000 max-size-buffers=0 max-size-bytes=0 ! "
        "volume name=monitor_gain ! pipewiresink mode=render sync=false", &error);
    if (!pipeline_ || error) {
        auto message = consumeError(error, "Could not create the PipeWire audio monitor.");
        stop();
        return message;
    }

    GstElement* source = gst_device_create_element(input.device.get(), "selected_audio_input");
    if (!source) {
        stop();
        return "Could not open the selected PipeWire audio input.";
    }

    // GstDevice sets the session-local PipeWire target. Keep a removed target from
    // silently falling back to the system microphone.
    GstStructure* properties = gst_structure_new("properties", "node.dont-fallback", G_TYPE_STRING,
                                                  "true", nullptr);
    g_object_set(source, "stream-properties", properties, nullptr);
    gst_structure_free(properties);

    gst_bin_add(GST_BIN(pipeline_), source);
    GstElement* conversion = gst_bin_get_by_name(GST_BIN(pipeline_), "conversion");
    const bool linked = gst_element_link(source, conversion);
    gst_object_unref(conversion);
    if (!linked) {
        stop();
        return "Could not connect the selected audio input to the monitor.";
    }

    monitorGain_ = gst_bin_get_by_name(GST_BIN(pipeline_), "monitor_gain");
    bus_ = gst_element_get_bus(pipeline_);
    setMonitor(gain, muted);
    lastLevel_ = std::chrono::steady_clock::now();
    if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        auto update = poll();
        stop();
        return update.error.empty() ? "The PipeWire audio monitor could not start." : update.error;
    }
    return {};
}

void AudioMonitor::stop()
{
    if (!pipeline_)
        return;

    gst_element_set_state(pipeline_, GST_STATE_NULL);
    if (monitorGain_)
        gst_object_unref(std::exchange(monitorGain_, nullptr));
    if (bus_)
        gst_object_unref(std::exchange(bus_, nullptr));
    gst_object_unref(std::exchange(pipeline_, nullptr));
}

void AudioMonitor::setMonitor(double gain, bool muted)
{
    if (monitorGain_)
        g_object_set(monitorGain_, "volume", std::clamp(gain, 0.0, 1.0), "mute", muted, nullptr);
}

AudioMonitorUpdate AudioMonitor::poll()
{
    AudioMonitorUpdate update;
    if (!bus_)
        return update;

    constexpr auto types = static_cast<GstMessageType>(GST_MESSAGE_ERROR | GST_MESSAGE_EOS
                                                      | GST_MESSAGE_ELEMENT | GST_MESSAGE_LATENCY);
    while (GstMessage* message = gst_bus_pop_filtered(bus_, types)) {
        switch (GST_MESSAGE_TYPE(message)) {
        case GST_MESSAGE_ERROR: {
            GError* error = nullptr;
            gst_message_parse_error(message, &error, nullptr);
            update.error = consumeError(error, "The PipeWire audio monitor failed.");
            break;
        }
        case GST_MESSAGE_EOS:
            update.error = "The selected audio input disconnected.";
            break;
        case GST_MESSAGE_ELEMENT:
            if (const auto peak = readPeak(gst_message_get_structure(message))) {
                update.peakDbfs = peak;
                lastLevel_ = std::chrono::steady_clock::now();
            }
            break;
        case GST_MESSAGE_LATENCY:
            gst_bin_recalculate_latency(GST_BIN(pipeline_));
            break;
        default:
            break;
        }
        gst_message_unref(message);
        if (!update.error.empty())
            break;
    }

    if (update.error.empty() && std::chrono::steady_clock::now() - lastLevel_ > std::chrono::seconds(5))
        update.error = "No audio arrived from the selected input. Refresh the inputs or choose another.";
    if (!update.error.empty()) {
        stop();
        update.peakDbfs.reset();
    }
    return update;
}

} // namespace studio
