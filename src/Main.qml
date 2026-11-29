import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.freedesktop.gstreamer.Qt6GLVideoItem 1.0

ApplicationWindow {
    width: 1000
    height: 680
    minimumWidth: 680
    minimumHeight: 460
    visible: true
    title: qsTr("Open Elgato Studio")

    onClosing: studio.stopPreview()

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 12

        RowLayout {
            Layout.fillWidth: true

            Label { text: qsTr("Video source") }

            ComboBox {
                id: source
                Layout.fillWidth: true
                model: studio.sources
                enabled: !studio.active
                Accessible.name: qsTr("Video source")
                onActivated: index => {
                    studio.selectSource(index)
                    mode.currentIndex = 0
                }
            }

            Button {
                text: qsTr("Refresh")
                enabled: !studio.active
                onClicked: {
                    studio.refreshSources()
                    source.currentIndex = 0
                    mode.currentIndex = 0
                }
            }

            Button {
                text: studio.active ? qsTr("Stop preview") : qsTr("Start preview")
                onClicked: {
                    if (studio.active)
                        studio.stopPreview()
                    else
                        studio.startPreview(mode.currentIndex, preview)
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true

            Label { text: qsTr("Video mode") }

            ComboBox {
                id: mode
                Layout.fillWidth: true
                model: studio.videoModes
                enabled: !studio.active && count > 1
                Accessible.name: qsTr("Video mode")
            }
        }

        Label {
            Layout.fillWidth: true
            text: studio.videoModeStatus
            visible: !studio.active && text.length > 0
            wrapMode: Text.Wrap
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: "#161820"
            radius: 6
            clip: true

            GstGLQt6VideoItem {
                id: preview
                anchors.fill: parent
            }

            Rectangle {
                anchors.fill: parent
                visible: !studio.active
                color: parent.color

                Label {
                    anchors.centerIn: parent
                    text: qsTr("Preview is stopped")
                    color: "#e2e4ec"
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true

            Label {
                Layout.fillWidth: true
                text: studio.previewStatus
                wrapMode: Text.Wrap
            }

            Button {
                text: qsTr("Save PNG")
                enabled: studio.active && !studio.savingSnapshot
                onClicked: studio.saveSnapshot()
            }

            Button {
                text: qsTr("Open media folder")
                onClicked: studio.openMediaFolder()
            }
        }

        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: studio.snapshotStatus
            elide: Text.ElideRight
        }
    }
}
