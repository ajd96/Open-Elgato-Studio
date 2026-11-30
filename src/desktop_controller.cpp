#include "desktop_controller.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUrl>
#include <QUuid>
#include <QtConcurrentRun>

#include <algorithm>
#include <atomic>

namespace {

QString writeSnapshot(GstSample* frame, const QString& directory)
{
    std::string error;
    const auto png = studio::CaptureSession::encodePng(frame, error);
    if (!error.empty())
        return QString::fromStdString(error);
    if (!QDir().mkpath(directory))
        return DesktopController::tr("Could not create the media folder.");

    const QDir media(directory);
    QTemporaryFile temporary(media.filePath(QStringLiteral(".snapshot-XXXXXX")));
    const auto size = static_cast<qint64>(png.size());
    if (!temporary.open() || temporary.write(reinterpret_cast<const char*>(png.data()), size) != size
        || !temporary.flush())
        return DesktopController::tr("Could not write the snapshot.");
    temporary.close();

    const QString time = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString id = QUuid::createUuid().toString(QUuid::Id128);
    const QString name = QStringLiteral("Snapshot-%1-%2.png").arg(time, id);
    if (!temporary.rename(media.filePath(name)))
        return DesktopController::tr("Could not publish the snapshot.");

    temporary.setAutoRemove(false);
    return DesktopController::tr("Saved %1").arg(name);
}

} // namespace

class AudioPreviewWorker : public QObject {
    Q_OBJECT

public:
    AudioPreviewWorker()
        : timer_(new QTimer(this))
    {
        timer_->setInterval(50);
        connect(timer_, &QTimer::timeout, this, [this] {
            const auto update = monitor_.poll();
            if (!update.error.empty()) {
                timer_->stop();
                emit peakChanged(currentGeneration_, studio::AudioMonitor::meterFloor);
                emit statusChanged(currentGeneration_, QString::fromStdString(update.error));
            } else if (update.peakDbfs) {
                emit peakChanged(currentGeneration_, *update.peakDbfs);
                emit statusChanged(currentGeneration_, {});
            }
        });
    }

    void request(quint64 generation, std::shared_ptr<studio::AudioInput> input, double gain, bool muted)
    {
        requestedGeneration_.store(generation);
        QMetaObject::invokeMethod(this, [this, generation, input = std::move(input), gain, muted] {
            if (generation != requestedGeneration_.load())
                return;
            timer_->stop();
            monitor_.stop();
            currentGeneration_ = generation;
            if (!input)
                return;

            const auto error = monitor_.start(*input, gain, true);
            if (generation != requestedGeneration_.load()) {
                monitor_.stop();
                return;
            }
            if (!error.empty()) {
                emit statusChanged(generation, QString::fromStdString(error));
                return;
            }
            monitor_.setMonitor(gain, muted);
            timer_->start();
        }, Qt::QueuedConnection);
    }

    void applySettings(quint64 generation, double gain, bool muted)
    {
        QMetaObject::invokeMethod(this, [this, generation, gain, muted] {
            if (currentGeneration_ == generation && requestedGeneration_.load() == generation)
                monitor_.setMonitor(gain, muted);
        }, Qt::QueuedConnection);
    }

    void discover(quint64 generation)
    {
        QMetaObject::invokeMethod(this, [this, generation] {
            std::string error;
            auto inputs = std::make_shared<std::vector<studio::AudioInput>>(
                studio::discoverAudioInputs(error));
            emit inputsDiscovered(generation, std::move(inputs), QString::fromStdString(error));
        }, Qt::QueuedConnection);
    }

signals:
    void peakChanged(quint64 generation, double peak);
    void statusChanged(quint64 generation, const QString& status);
    void inputsDiscovered(quint64 generation, std::shared_ptr<std::vector<studio::AudioInput>> inputs,
                          const QString& status);

private:
    studio::AudioMonitor monitor_;
    QTimer* timer_;
    std::atomic<quint64> requestedGeneration_{0};
    quint64 currentGeneration_ = 0;
};

DesktopController::DesktopController(QObject* parent)
    : QObject(parent), audioWorker_(new AudioPreviewWorker)
{
    audioWorker_->moveToThread(&audioThread_);
    connect(&audioThread_, &QThread::finished, audioWorker_, &QObject::deleteLater);
    connect(audioWorker_, &AudioPreviewWorker::peakChanged, this, [this](quint64 generation, double peak) {
        if (generation == audioGeneration_)
            updateAudioPeak(peak);
    });
    connect(audioWorker_, &AudioPreviewWorker::statusChanged, this,
            [this](quint64 generation, const QString& status) {
        if (generation == audioGeneration_)
            updateAudioStatus(status);
    });
    connect(audioWorker_, &AudioPreviewWorker::inputsDiscovered, this,
            [this](quint64 generation, std::shared_ptr<std::vector<studio::AudioInput>> inputs,
                   const QString& status) {
        if (generation != audioDiscoveryGeneration_)
            return;
        audioInputs_ = std::move(*inputs);
        for (const auto& input : audioInputs_)
            audioLabels_.append(QString::fromStdString(input.label));
        audioDiscoveryStatus_ = status;
        updateAudioStatus(status);
        emit audioInputsChanged();
    });
    audioThread_.start();
    refreshSources();
    connect(&snapshotWatcher_, &QFutureWatcher<QString>::finished, this, [this] {
        snapshotStatus_ = snapshotWatcher_.result();
        savingSnapshot_ = false;
        emit snapshotStatusChanged();
    });
    busTimer_.setInterval(50);
    connect(&busTimer_, &QTimer::timeout, this, [this] {
        for (const auto& status : session_.pollStatus()) {
            updatePreviewStatus(QString::fromStdString(status.message));
            if (status.kind == studio::CaptureStatus::Kind::stopped) {
                previewReady_ = false;
                restartAudioMonitor();
                busTimer_.stop();
                emit activeChanged();
            } else if (!previewReady_ && session_.active()) {
                previewReady_ = true;
                restartAudioMonitor();
            }
        }
    });
}

DesktopController::~DesktopController()
{
    snapshotWatcher_.waitForFinished();
    audioThread_.quit();
    audioThread_.wait();
}

void DesktopController::refreshSources()
{
    if (active())
        return;

    devices_ = studio::discoverVideoDevices();
    sourceLabels_ = {tr("Synthetic test pattern")};
    for (const auto& device : devices_) {
        const auto name = QString::fromStdString(device.label);
        const auto node = QString::fromStdString(device.path).section('/', -1);
        sourceLabels_.append(tr("%1 (%2)").arg(name, node));
    }
    selectSource(0);
    emit sourcesChanged();

    refreshAudioInputs();
}

void DesktopController::refreshAudioInputs()
{
    audioInputs_.clear();
    audioLabels_ = {tr("Video only")};
    audioDiscoveryStatus_.clear();
    selectAudioInput(0);
    emit audioInputsChanged();
    audioWorker_->discover(++audioDiscoveryGeneration_);
}

void DesktopController::selectSource(int sourceIndex)
{
    if (active() || sourceIndex < 0
        || static_cast<std::size_t>(sourceIndex) > devices_.size())
        return;

    sourceIndex_ = static_cast<std::size_t>(sourceIndex);
    modeLabels_ = {tr("Auto")};
    modeStatus_.clear();
    modes_.clear();
    if (sourceIndex_ != 0) {
        std::string error;
        modes_ = session_.cameraModes(devices_[sourceIndex_ - 1].path, error);
        for (const auto& mode : modes_)
            modeLabels_.append(QString::fromStdString(mode.description));
        if (!error.empty())
            modeStatus_ = QString::fromStdString(error);
        else if (modes_.empty())
            modeStatus_ = tr("This device reports no discrete raw or MJPEG modes. Auto is available.");
    }
    emit videoModesChanged();
}

void DesktopController::selectAudioInput(int inputIndex)
{
    if (inputIndex < 0 || static_cast<std::size_t>(inputIndex) > audioInputs_.size())
        return;

    audioInputIndex_ = static_cast<std::size_t>(inputIndex);
    restartAudioMonitor();
}

void DesktopController::setMonitorGain(double gain)
{
    gain = std::clamp(gain, 0.0, 1.0);
    if (monitorGain_ == gain)
        return;
    monitorGain_ = gain;
    applyMonitorSettings();
    emit monitorSettingsChanged();
}

void DesktopController::setMonitorMuted(bool muted)
{
    if (monitorMuted_ == muted)
        return;
    monitorMuted_ = muted;
    applyMonitorSettings();
    emit monitorSettingsChanged();
}

void DesktopController::restartAudioMonitor()
{
    updateAudioPeak(studio::AudioMonitor::meterFloor);
    ++audioGeneration_;
    if (!previewReady_ || audioInputIndex_ == 0) {
        audioWorker_->request(audioGeneration_, nullptr, monitorGain_, monitorMuted_);
        updateAudioStatus(audioDiscoveryStatus_);
        return;
    }

    const auto& selected = audioInputs_[audioInputIndex_ - 1];
    auto input = std::make_shared<studio::AudioInput>();
    input->device.reset(GST_DEVICE(gst_object_ref(selected.device.get())));
    audioWorker_->request(audioGeneration_, std::move(input), monitorGain_, monitorMuted_);
    updateAudioStatus(tr("Waiting for audio…"));
}

void DesktopController::applyMonitorSettings()
{
    audioWorker_->applySettings(audioGeneration_, monitorGain_, monitorMuted_);
}

void DesktopController::updateAudioStatus(const QString& status)
{
    if (audioStatus_ == status)
        return;
    audioStatus_ = status;
    emit audioStatusChanged();
}

void DesktopController::updateAudioPeak(double peak)
{
    if (audioPeak_ == peak)
        return;
    audioPeak_ = peak;
    emit audioPeakChanged();
}

void DesktopController::startPreview(int modeIndex, QQuickItem* previewItem)
{
    if (active() || !previewItem || modeIndex < 0
        || static_cast<std::size_t>(modeIndex) > modes_.size())
        return;

    const std::string path = sourceIndex_ == 0 ? std::string{} : devices_[sourceIndex_ - 1].path;
    GstCaps* mode = modeIndex == 0 ? nullptr : modes_[modeIndex - 1].caps.get();
    updatePreviewStatus(tr("Starting preview…"));
    const auto error = session_.start(path, previewItem, mode);
    if (!error.empty()) {
        updatePreviewStatus(QString::fromStdString(error));
        return;
    }

    busTimer_.start();
    emit activeChanged();
}

void DesktopController::stopPreview()
{
    if (!active())
        return;

    busTimer_.stop();
    previewReady_ = false;
    restartAudioMonitor();
    session_.stop();
    updatePreviewStatus(tr("Preview stopped."));
    emit activeChanged();
}

void DesktopController::saveSnapshot()
{
    if (!active() || savingSnapshot_)
        return;

    auto frame = session_.takeSnapshotFrame();
    if (!frame) {
        snapshotStatus_ = tr("No preview frame is ready. Try again once video is visible.");
        emit snapshotStatusChanged();
        return;
    }

    savingSnapshot_ = true;
    snapshotStatus_ = tr("Saving snapshot…");
    emit snapshotStatusChanged();

    snapshotWatcher_.setFuture(QtConcurrent::run(
        [frame = std::move(frame), directory = mediaDirectory()] {
            return writeSnapshot(frame.get(), directory);
        }));
}

void DesktopController::openMediaFolder()
{
    const auto directory = mediaDirectory();
    if (!QDir().mkpath(directory) || !QDesktopServices::openUrl(QUrl::fromLocalFile(directory))) {
        snapshotStatus_ = tr("Could not open the media folder.");
        emit snapshotStatusChanged();
    }
}

QString DesktopController::mediaDirectory()
{
    const auto videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    return QDir(videos.isEmpty() ? QDir::homePath() : videos)
        .filePath(QStringLiteral("Open Elgato Studio"));
}

void DesktopController::updatePreviewStatus(const QString& status)
{
    previewStatus_ = status;
    emit previewStatusChanged();
}

#include "desktop_controller.moc"
