#pragma once

#include "audio_monitor.h"
#include "capture_session.h"
#include "video_devices.h"

#include <QFutureWatcher>
#include <QObject>
#include <QQuickItem>
#include <QStringList>
#include <QThread>
#include <QTimer>

class AudioPreviewWorker;

class DesktopController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList sources READ sources NOTIFY sourcesChanged)
    Q_PROPERTY(QStringList videoModes READ videoModes NOTIFY videoModesChanged)
    Q_PROPERTY(QString videoModeStatus READ videoModeStatus NOTIFY videoModesChanged)
    Q_PROPERTY(QString previewStatus READ previewStatus NOTIFY previewStatusChanged)
    Q_PROPERTY(QString snapshotStatus READ snapshotStatus NOTIFY snapshotStatusChanged)
    Q_PROPERTY(QStringList audioInputs READ audioInputs NOTIFY audioInputsChanged)
    Q_PROPERTY(QString audioStatus READ audioStatus NOTIFY audioStatusChanged)
    Q_PROPERTY(double audioPeak READ audioPeak NOTIFY audioPeakChanged)
    Q_PROPERTY(double monitorGain READ monitorGain NOTIFY monitorSettingsChanged)
    Q_PROPERTY(bool monitorMuted READ monitorMuted NOTIFY monitorSettingsChanged)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool savingSnapshot READ savingSnapshot NOTIFY snapshotStatusChanged)

public:
    explicit DesktopController(QObject* parent = nullptr);
    ~DesktopController() override;

    QStringList sources() const { return sourceLabels_; }
    QStringList videoModes() const { return modeLabels_; }
    QString videoModeStatus() const { return modeStatus_; }
    QString previewStatus() const { return previewStatus_; }
    QString snapshotStatus() const { return snapshotStatus_; }
    QStringList audioInputs() const { return audioLabels_; }
    QString audioStatus() const { return audioStatus_; }
    double audioPeak() const { return audioPeak_; }
    double monitorGain() const { return monitorGain_; }
    bool monitorMuted() const { return monitorMuted_; }
    bool active() const { return session_.active(); }
    bool savingSnapshot() const { return savingSnapshot_; }

    Q_INVOKABLE void refreshSources();
    Q_INVOKABLE void selectSource(int sourceIndex);
    Q_INVOKABLE void selectAudioInput(int inputIndex);
    Q_INVOKABLE void setMonitorGain(double gain);
    Q_INVOKABLE void setMonitorMuted(bool muted);
    Q_INVOKABLE void startPreview(int modeIndex, QQuickItem* previewItem);
    Q_INVOKABLE void stopPreview();
    Q_INVOKABLE void saveSnapshot();
    Q_INVOKABLE void openMediaFolder();

signals:
    void sourcesChanged();
    void videoModesChanged();
    void previewStatusChanged();
    void snapshotStatusChanged();
    void audioInputsChanged();
    void audioStatusChanged();
    void audioPeakChanged();
    void monitorSettingsChanged();
    void activeChanged();

private:
    void updatePreviewStatus(const QString& status);
    void updateAudioStatus(const QString& status);
    void updateAudioPeak(double peak);
    void restartAudioMonitor();
    void applyMonitorSettings();
    void refreshAudioInputs();
    static QString mediaDirectory();

    studio::CaptureSession session_;
    QThread audioThread_;
    AudioPreviewWorker* audioWorker_{};
    quint64 audioGeneration_ = 0;
    quint64 audioDiscoveryGeneration_ = 0;
    std::vector<studio::AudioInput> audioInputs_;
    QStringList audioLabels_;
    std::size_t audioInputIndex_ = 0;
    QString audioDiscoveryStatus_;
    QString audioStatus_;
    double audioPeak_ = studio::AudioMonitor::meterFloor;
    double monitorGain_ = 0.5;
    bool monitorMuted_ = true;
    bool previewReady_ = false;
    std::vector<studio::VideoDevice> devices_;
    QStringList sourceLabels_;
    std::size_t sourceIndex_ = 0;
    std::vector<studio::VideoMode> modes_;
    QStringList modeLabels_;
    QString modeStatus_;
    QString previewStatus_ = tr("Choose a source to start preview.");
    QString snapshotStatus_;
    bool savingSnapshot_ = false;
    QFutureWatcher<QString> snapshotWatcher_;
    QTimer busTimer_;
};
