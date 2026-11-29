#pragma once

#include "capture_session.h"
#include "video_devices.h"

#include <QFutureWatcher>
#include <QObject>
#include <QQuickItem>
#include <QStringList>
#include <QTimer>

class DesktopController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList sources READ sources NOTIFY sourcesChanged)
    Q_PROPERTY(QString previewStatus READ previewStatus NOTIFY previewStatusChanged)
    Q_PROPERTY(QString snapshotStatus READ snapshotStatus NOTIFY snapshotStatusChanged)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool savingSnapshot READ savingSnapshot NOTIFY snapshotStatusChanged)

public:
    explicit DesktopController(QObject* parent = nullptr);
    ~DesktopController() override;

    QStringList sources() const { return sourceLabels_; }
    QString previewStatus() const { return previewStatus_; }
    QString snapshotStatus() const { return snapshotStatus_; }
    bool active() const { return session_.active(); }
    bool savingSnapshot() const { return savingSnapshot_; }

    Q_INVOKABLE void refreshSources();
    Q_INVOKABLE void startPreview(int sourceIndex, QQuickItem* previewItem);
    Q_INVOKABLE void stopPreview();
    Q_INVOKABLE void saveSnapshot();
    Q_INVOKABLE void openMediaFolder();

signals:
    void sourcesChanged();
    void previewStatusChanged();
    void snapshotStatusChanged();
    void activeChanged();

private:
    void updatePreviewStatus(const QString& status);
    static QString mediaDirectory();

    studio::CaptureSession session_;
    std::vector<studio::VideoDevice> devices_;
    QStringList sourceLabels_;
    QString previewStatus_ = tr("Choose a source to start preview.");
    QString snapshotStatus_;
    bool savingSnapshot_ = false;
    QFutureWatcher<QString> snapshotWatcher_;
    QTimer busTimer_;
};
