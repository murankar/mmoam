import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Every backup under the chosen folder, newest first. Back-ups and restores
// are explicit actions: C++ owns the files and the confirmation plan, QML owns
// the list, the badges and the two questions asked before anything changes.
Item {
    id: backups
    objectName: "backupsView"

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool dialogOpen: restoreConfirm.opened || deleteConfirm.opened
    property int typeFilter: 0

    // Reading backups makes the list rebind when a job finishes.
    readonly property var rows: backupManager.backups.filter(function (row) {
        if (backups.typeFilter === 0)
            return true
        if (backups.typeFilter === 1)
            return row.kind === "savedvars" || row.kind === "unknown"
        return row.kind !== "savedvars" && row.kind !== "unknown"
    })

    signal openSettingsRequested()

    function refresh() { backupManager.refresh() }
    function focusContent() { list.forceActiveFocus() }
    function backUpNow() { backupManager.backUpNow() }
    function prepareRestore(path) { backupManager.prepareRestore(path) }
    function confirmRestore() { backupManager.confirmRestore() }
    function cancelRestore() { backupManager.cancelRestore() }
    function clearError() { backupManager.clearError() }

    function kindLabel(kind) {
        if (kind === "savedvars") return qsTr("SavedVariables")
        if (kind === "update") return qsTr("Add-on update")
        if (kind === "remove") return qsTr("Add-on remove")
        if (kind === "restore") return qsTr("Restore")
        return qsTr("Backup")
    }

    function dateLabel(ms) {
        if (!ms) return qsTr("Unknown date")
        return new Date(ms).toLocaleString(Qt.locale(translator.language), "dd MMM yyyy HH:mm")
    }

    function sizeLabel(bytes) {
        if (!bytes) return ""
        const value = bytes >= 1048576 ? (bytes / 1048576) : (bytes / 1024)
        return value.toLocaleString(Qt.locale(translator.language), 'f', 1)
               + (bytes >= 1048576 ? " MB" : " kB")
    }

    function confirmDelete(path) {
        deleteConfirm.deletePath = path
        deleteConfirm.deleteLabel = backups.titleFor(path)
        deleteConfirm.open()
    }

    function titleFor(path) {
        for (let i = 0; i < backupManager.backups.length; ++i)
            if (backupManager.backups[i].path === path)
                return backups.dateLabel(backupManager.backups[i].timestamp)
        return ""
    }

    // Look-harness helpers: show a real dialog without touching user settings.
    function showRestoreDialog() {
        const list = backupManager.backups
        if (list.length === 0) return
        let path = list[0].path
        for (let i = 0; i < list.length; ++i)
            if (list[i].kind === "savedvars") { path = list[i].path; break }
        backupManager.prepareRestore(path)
    }
    function showDeleteDialog() {
        if (backupManager.backups.length > 0)
            backups.confirmDelete(backupManager.backups[0].path)
    }

    Connections {
        target: backupManager
        function onRestorePlanChanged() {
            if (Object.keys(backupManager.restorePlan).length > 0) {
                restoreConfirm.plan = backupManager.restorePlan
                restoreConfirm.open()
            } else if (restoreConfirm.opened) {
                restoreConfirm.close()
            }
        }
        function onOperationFinished(ok) {
            if (ok && deleteConfirm.opened) deleteConfirm.close()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label {
                text: qsTr("Backups")
                font.pixelSize: 26
                font.bold: true
                elide: Text.ElideRight
            }
            Item { Layout.fillWidth: true }
            Label {
                objectName: "backupsSummary"
                text: qsTr("%1 backups").arg(backupManager.backups.length)
                color: theme.colors.muted || theme.foreground
                elide: Text.ElideRight
            }
            Button {
                id: backUpNowButton
                objectName: "backUpNowButton"
                text: qsTr("Back up now")
                enabled: backend.setupComplete && !backupManager.busy
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: backups.backUpNow()
                contentItem: Label {
                    text: backUpNowButton.text
                    font: backUpNowButton.font
                    color: backUpNowButton.enabled ? theme.accent : theme.colors.muted || theme.foreground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Button {
                id: refreshBackupsButton
                objectName: "refreshBackupsButton"
                text: qsTr("Refresh")
                enabled: !backupManager.busy
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: backups.refresh()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            visible: !backend.setupComplete
            color: theme.colors.selection || theme.background
            radius: Math.min(4, theme.radius)
            implicitHeight: setupRow.implicitHeight + 20
            RowLayout {
                id: setupRow
                anchors.fill: parent
                anchors.margins: 10
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Set your backup folder in Settings before managing backups.")
                    wrapMode: Text.Wrap
                    color: theme.foreground
                }
                Button {
                    text: qsTr("Open Settings")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: backups.openSettingsRequested()
                }
            }
        }

        Label {
            objectName: "backupsStatus"
            Layout.fillWidth: true
            visible: backupManager.statusMessage !== ""
            text: backupManager.statusMessage
            wrapMode: Text.Wrap
            color: theme.accent
        }

        Label {
            objectName: "backupsError"
            Layout.fillWidth: true
            visible: backupManager.error !== ""
            text: backupManager.error
            wrapMode: Text.Wrap
            color: theme.colors.red || theme.foreground
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                text: qsTr("Type")
                color: theme.colors.muted || theme.foreground
            }
            ComboBox {
                id: typeCombo
                objectName: "backupTypeFilter"
                Layout.preferredWidth: 200
                model: [qsTr("All"), qsTr("SavedVariables"), qsTr("Add-ons")]
                currentIndex: backups.typeFilter
                onActivated: backups.typeFilter = index
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
            }
        }

        Label {
            objectName: "backupsHint"
            Layout.fillWidth: true
            // Where the app can tell whether the game is running, the check
            // does it and refuses. Where it cannot (Windows), the app says
            // so instead of pretending it checks.
            text: (typeof backend !== "undefined" && backend.esoRunningCheckAvailable)
                  ? qsTr("Close The Elder Scrolls Online before restoring.")
                  : qsTr("Close The Elder Scrolls Online before restoring. This app cannot check whether the game is running on this platform.")
            visible: backups.rows.length > 0
            wrapMode: Text.Wrap
            color: theme.colors.muted || theme.foreground
            font.pixelSize: 12
        }

        ListView {
            id: list
            objectName: "backupsList"
            Layout.fillWidth: true
            Layout.fillHeight: backups.rows.length > 0
            clip: true
            model: backups.rows
            spacing: 2
            currentIndex: -1
            ScrollBar.vertical: ScrollBar {
                objectName: "backupsListScrollBar"
                policy: ScrollBar.AsNeeded
            }
            delegate: Item {
                id: row
                required property var modelData
                required property int index
                width: ListView.view.width
                height: 92

                MouseArea {
                    anchors.fill: parent
                    preventStealing: true
                    onClicked: list.currentIndex = row.index
                }
                Rectangle {
                    anchors.fill: parent
                    color: ListView.isCurrentItem ? theme.colors.selection || theme.background : "transparent"
                    radius: Math.min(4, theme.radius)
                }
                Rectangle {
                    objectName: "rowDivider"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: theme.colors.selection || theme.background
                    opacity: 0.7
                }

                ColumnLayout {
                    anchors.left: parent.left
                    anchors.leftMargin: 10
                    anchors.right: restoreButton.left
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Rectangle {
                            Layout.preferredWidth: badge.implicitWidth + 16
                            Layout.preferredHeight: 24
                            color: theme.accent
                            radius: Math.min(4, theme.radius)
                            Label {
                                id: badge
                                anchors.centerIn: parent
                                text: backups.kindLabel(row.modelData.kind)
                                color: theme.accentForeground
                                font.pixelSize: 12
                                font.bold: true
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: backups.dateLabel(row.modelData.timestamp)
                                  + (row.modelData.label === "pre-restore" ? "  ·  " + qsTr("Before restore") : "")
                            elide: Text.ElideRight
                            color: theme.foreground
                            font.bold: true
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.addonNames !== ""
                              ? row.modelData.addonNames : qsTr("No add-ons recorded")
                        elide: Text.ElideMiddle
                        color: theme.colors.light_foreground || theme.foreground
                        font.pixelSize: 12
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.detail
                        elide: Text.ElideRight
                        color: theme.colors.muted || theme.foreground
                        font.pixelSize: 12
                    }
                }

                Button {
                    id: restoreButton
                    objectName: "restoreBackupButton"
                    anchors.right: deleteButton.left
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    enabled: !backupManager.busy
                    text: qsTr("Restore")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: backups.prepareRestore(row.modelData.path)
                }
                Button {
                    id: deleteButton
                    objectName: "deleteBackupButton"
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    enabled: !backupManager.busy
                    text: qsTr("Delete")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: backups.confirmDelete(row.modelData.path)
                }
            }
        }

        Label {
            objectName: "backupsEmpty"
            Layout.fillWidth: true
            Layout.fillHeight: backups.rows.length === 0
            visible: backups.rows.length === 0
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
            color: theme.colors.muted || theme.foreground
            text: backend.setupComplete
                  ? (backupManager.backups.length === 0
                        ? qsTr("No backups yet — back up your settings before updating add-ons")
                        : qsTr("No backups match this filter."))
                  : qsTr("Set your backup folder in Settings, then back up your SavedVariables.")
        }
    }

    // The restore question spells out which add-ons own the files, which are
    // missing and will be reinstalled, and that current settings are saved
    // first. Nothing is touched until the primary button is pressed.
    Dialog {
        id: restoreConfirm
        objectName: "restoreConfirmDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Restore backup?")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 600
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        property var plan: ({})
        readonly property var addons: plan.addons || []
        readonly property bool reinstall: plan.kind === "savedvars" && plan.uids.length > 0

        onOpened: restoreArea.forceActiveFocus()
        onRejected: backupManager.cancelRestore()

        Flickable {
            id: restoreArea
            implicitWidth: 540
            implicitHeight: Math.min(380, restoreColumn.implicitHeight + 8)
            clip: true
            contentWidth: width
            contentHeight: restoreColumn.implicitHeight
            ScrollBar.vertical: ScrollBar {
                objectName: "restoreAreaScrollBar"
                policy: ScrollBar.AsNeeded
            }
            Keys.onEscapePressed: backupManager.cancelRestore()
            ColumnLayout {
                id: restoreColumn
                width: restoreArea.width
                spacing: 8
                LayoutMirroring.enabled: backups.rightToLeft
                LayoutMirroring.childrenInherit: true

                Label {
                    objectName: "restoreIntro"
                    Layout.fillWidth: true
                    text: qsTr("Restore the backup from %1?").arg(backups.dateLabel(restoreConfirm.plan.timestamp))
                    wrapMode: Text.Wrap
                    color: theme.foreground
                }
                Label {
                    objectName: "restoreRunningWarning"
                    Layout.fillWidth: true
                    visible: restoreConfirm.plan.esoRunning === true
                    text: qsTr("Close The Elder Scrolls Online first")
                    wrapMode: Text.Wrap
                    color: theme.colors.red || theme.foreground
                    font.bold: true
                }

                Label {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    visible: restoreConfirm.plan.kind === "savedvars" && restoreConfirm.addons.length > 0
                    text: qsTr("These add-ons own the saved files:")
                    font.bold: true
                    color: theme.accent
                }
                Repeater {
                    model: restoreConfirm.addons
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 8
                        Label {
                            Layout.fillWidth: true
                            text: modelData.name + (modelData.folder ? "  ·  " + modelData.folder : "")
                                  + (modelData.present ? "  ·  " + qsTr("installed") : "  ·  " + qsTr("missing"))
                            elide: Text.ElideRight
                            color: theme.foreground
                            font.pixelSize: 13
                        }
                    }
                }

                Label {
                    objectName: "restoreMissing"
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    visible: restoreConfirm.plan.missingCount > 0
                    text: qsTr("Missing add-ons that will be reinstalled: %1").arg(restoreConfirm.plan.missingNames)
                    wrapMode: Text.Wrap
                    color: theme.accent
                }
                Label {
                    objectName: "restoreCannot"
                    Layout.fillWidth: true
                    visible: restoreConfirm.plan.cannotReinstallNames !== ""
                    text: qsTr("Cannot reinstall automatically: %1. The files will be restored; install these add-ons manually.").arg(restoreConfirm.plan.cannotReinstallNames)
                    wrapMode: Text.Wrap
                    color: theme.colors.red || theme.foreground
                }
                Label {
                    Layout.fillWidth: true
                    visible: restoreConfirm.plan.kind !== "savedvars" && restoreConfirm.plan.addonNames !== ""
                    text: qsTr("Add-on files to restore: %1").arg(restoreConfirm.plan.addonNames)
                    wrapMode: Text.Wrap
                }
                Label {
                    objectName: "restoreSafety"
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    text: restoreConfirm.plan.kind === "savedvars"
                          ? qsTr("Your current SavedVariables will be backed up first.")
                          : qsTr("Current versions of these add-ons will be backed up first.")
                    wrapMode: Text.Wrap
                    color: theme.foreground
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("%1 files · %2").arg(restoreConfirm.plan.fileCount)
                          .arg(backups.sizeLabel(restoreConfirm.plan.byteCount))
                    visible: restoreConfirm.plan.kind === "savedvars"
                    color: theme.colors.muted || theme.foreground
                }
            }
        }

        footer: Item {
            implicitHeight: restoreConfirmFooter.implicitHeight + 20
            RowLayout {
                id: restoreConfirmFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                LayoutMirroring.enabled: backups.rightToLeft
                LayoutMirroring.childrenInherit: true
                Button {
                    objectName: "restoreCancelButton"
                    text: qsTr("Cancel")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: backupManager.cancelRestore()
                }
                Item { Layout.fillWidth: true }
                Button {
                    id: restorePrimary
                    objectName: "restoreConfirmButton"
                    text: restoreConfirm.reinstall ? qsTr("Reinstall add-ons and restore") : qsTr("Restore")
                    enabled: restoreConfirm.plan.esoRunning !== true
                    highlighted: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: backupManager.confirmRestore()
                    background: Rectangle {
                        color: theme.accent
                        radius: Math.min(4, theme.radius)
                    }
                    contentItem: Label {
                        text: restorePrimary.text
                        font: restorePrimary.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    Dialog {
        id: deleteConfirm
        objectName: "deleteBackupDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Delete backup?")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 420
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        property string deletePath: ""
        property string deleteLabel: ""

        Label {
            objectName: "deleteBackupMessage"
            width: 380
            wrapMode: Text.Wrap
            LayoutMirroring.enabled: backups.rightToLeft
            text: qsTr("Delete the backup from %1? Only this backup folder is removed.").arg(deleteConfirm.deleteLabel)
        }
        footer: Item {
            implicitHeight: deleteConfirmFooter.implicitHeight + 20
            RowLayout {
                id: deleteConfirmFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                LayoutMirroring.enabled: backups.rightToLeft
                LayoutMirroring.childrenInherit: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: deleteConfirm.close()
                }
                Button {
                    id: deletePrimary
                    objectName: "deleteConfirmButton"
                    text: qsTr("Delete")
                    highlighted: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: {
                        backupManager.deleteBackup(deleteConfirm.deletePath)
                        deleteConfirm.close()
                    }
                    background: Rectangle {
                        color: theme.accent
                        radius: Math.min(4, theme.radius)
                    }
                    contentItem: Label {
                        text: deletePrimary.text
                        font: deletePrimary.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
