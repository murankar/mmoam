import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Tamriel Trade Centre updater: mode, interval, auto-off and region controls
// at the top, the updater's output below. C++ owns the downloads, the
// background service and the log; QML only reflects and edits them.
Item {
    id: ttcView
    objectName: "ttcView"

    // The app and the TTC tests provide ttcManager; QML tests that only
    // exercise other views may load the window without it.
    readonly property var ttc: typeof ttcManager !== "undefined" ? ttcManager : null
    readonly property bool typing: intervalSpin.activeFocus || autoOffSpin.activeFocus

    function modeIndex(mode) {
        if (mode === "whileOpen") return 1
        if (mode === "persistent") return 2
        return 0
    }
    function modeForIndex(index) {
        if (index === 1) return "whileOpen"
        if (index === 2) return "persistent"
        return "off"
    }
    function regionIndex(region) {
        if (region === "eu") return 1
        if (region === "both") return 2
        return 0
    }
    function regionForIndex(index) {
        if (index === 1) return "eu"
        if (index === 2) return "both"
        return "na"
    }
    function focusContent() { modeCombo.forceActiveFocus() }

    // User picks break the combo bindings, so keep them in sync with the
    // manager when a setting changes from anywhere else.
    Connections {
        target: ttcView.ttc
        function onModeChanged() {
            modeCombo.currentIndex = ttcView.modeIndex(ttcView.ttc ? ttcView.ttc.mode : "off")
        }
        function onIntervalSecondsChanged() {
            intervalSpin.value = ttcView.ttc ? ttcView.ttc.intervalSeconds : 1
        }
        function onAutoOffHoursChanged() {
            autoOffSpin.value = ttcView.ttc ? ttcView.ttc.autoOffHours : 6
        }
        function onRegionChanged() {
            regionCombo.currentIndex = ttcView.regionIndex(ttcView.ttc ? ttcView.ttc.region : "na")
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 12

        Label {
            Layout.fillWidth: true
            text: qsTr("TTC")
            font.pixelSize: 26
            font.bold: true
            elide: Text.ElideRight
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    text: qsTr("Mode")
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
                ComboBox {
                    id: modeCombo
                    objectName: "ttcModeCombo"
                    Layout.fillWidth: true
                    model: [qsTr("Off"), qsTr("While MMO Addon Manager is open"), qsTr("Persistent")]
                    currentIndex: ttcView.modeIndex(ttcView.ttc ? ttcView.ttc.mode : "off")
                    Material.roundedScale: theme.radius
                    onActivated: function (index) {
                        if (ttcView.ttc)
                            ttcView.ttc.mode = ttcView.modeForIndex(index)
                    }
                }
            }

            ColumnLayout {
                spacing: 2
                Label {
                    text: qsTr("Region")
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
                ComboBox {
                    id: regionCombo
                    objectName: "ttcRegionCombo"
                    model: [qsTr("NA"), qsTr("EU"), qsTr("NA and EU")]
                    currentIndex: ttcView.regionIndex(ttcView.ttc ? ttcView.ttc.region : "na")
                    Material.roundedScale: theme.radius
                    onActivated: function (index) {
                        if (ttcView.ttc)
                            ttcView.ttc.region = ttcView.regionForIndex(index)
                    }
                }
            }

            Button {
                id: updateButton
                objectName: "ttcUpdateButton"
                Layout.alignment: Qt.AlignBottom
                text: qsTr("Update now")
                enabled: ttcView.ttc ? !ttcView.ttc.busy : false
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: {
                    if (ttcView.ttc)
                        ttcView.ttc.runOnce()
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            ColumnLayout {
                spacing: 2
                Label {
                    text: qsTr("Interval")
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
                SpinBox {
                    id: intervalSpin
                    objectName: "ttcIntervalSpin"
                    from: 900
                    to: 86400
                    textFromValue: function (value) { return value + qsTr(" s") }
                    valueFromText: function (text) {
                        const parsed = parseInt(text, 10)
                        return isNaN(parsed) ? value : Math.max(from, Math.min(to, parsed))
                    }
                    value: ttcView.ttc ? ttcView.ttc.intervalSeconds : 1
                    Material.roundedScale: theme.radius
                    onValueModified: {
                        if (ttcView.ttc)
                            ttcView.ttc.intervalSeconds = value
                    }
                }
            }

            ColumnLayout {
                spacing: 2
                Label {
                    text: qsTr("Auto-off")
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
                SpinBox {
                    id: autoOffSpin
                    objectName: "ttcAutoOffSpin"
                    from: 0
                    to: 168
                    textFromValue: function (value) { return value + qsTr(" h") }
                    valueFromText: function (text) {
                        const parsed = parseInt(text, 10)
                        return isNaN(parsed) ? value : Math.max(from, Math.min(to, parsed))
                    }
                    value: ttcView.ttc ? ttcView.ttc.autoOffHours : 6
                    Material.roundedScale: theme.radius
                    onValueModified: {
                        if (ttcView.ttc)
                            ttcView.ttc.autoOffHours = value
                    }
                }
            }

            Item { Layout.fillWidth: true }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Auto-off stops the background service after this time; 0 means never. Opening MMO Addon Manager resets the timer.")
            color: theme.colors.muted || theme.foreground
            font.pixelSize: 12
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label {
                objectName: "ttcServiceState"
                text: ttcView.ttc ? ttcView.ttc.serviceState : ""
                color: theme.colors.muted || theme.foreground
                font.pixelSize: 12
            }
            Label {
                objectName: "ttcStatusMessage"
                Layout.fillWidth: true
                text: ttcView.ttc ? ttcView.ttc.statusMessage : ""
                visible: text !== ""
                wrapMode: Text.Wrap
                color: theme.accent
                elide: Text.ElideRight
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 4
            text: qsTr("Output")
            font.bold: true
            color: theme.accent
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: theme.colors.lighter_background || theme.background
            border.color: theme.colors.selection || theme.background
            radius: Math.min(4, theme.radius)

            ScrollView {
                id: logScroll
                anchors.fill: parent
                anchors.margins: 1
                clip: true

                TextArea {
                    id: logArea
                    objectName: "ttcLogText"
                    text: ttcView.ttc ? ttcView.ttc.logText : ""
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    font.family: "monospace"
                    color: theme.foreground
                    selectionColor: theme.accent
                    selectedTextColor: theme.accentForeground
                    width: logScroll.availableWidth
                }
            }
        }
    }
}
