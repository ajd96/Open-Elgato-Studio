#include "desktop_controller.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUrl>
#include <QUuid>
#include <QtConcurrentRun>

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

DesktopController::DesktopController(QObject* parent)
    : QObject(parent)
{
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
                busTimer_.stop();
                emit activeChanged();
            }
        }
    });
}

DesktopController::~DesktopController()
{
    snapshotWatcher_.waitForFinished();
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
