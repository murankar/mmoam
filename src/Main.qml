import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1000
    height: 680
    minimumWidth: 720
    minimumHeight: 520
    visible: true
    title: qsTr("MMO Addon Manager")
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool dependencyDialogOpen: dependencyDialog.opened
    readonly property bool typing: addonField.activeFocus || backupField.activeFocus
                                   || win.dependencyDialogOpen
                                   || (win.section === 0 && browsePage.searchActive)
                                   || (win.section === 1 && (installedPage.searchActive || installedPage.dialogOpen))
                                   || (win.section === 2 && backupsPage.dialogOpen)
    property int section: 0
    property bool firstRunDismissed: false

    function save() {
        backend.saveSettings(addonField.text, backupField.text,
                             serverCombo.currentIndex === 1 ? "liveeu" : "live")
    }

    Component.onCompleted: if (!backend.setupComplete) firstRun.open()
    onSectionChanged: {
        if (win.section === 0) browsePage.focusSearch()
        else if (win.section === 1) installedPage.focusSearch()
        else if (win.section === 2) backupsPage.refresh()
        else {
            browsePage.releaseFocus()
            installedPage.releaseFocus()
        }
    }
    Connections {
        target: backend
        function onSetupCompleteChanged() {
            if (backend.setupComplete && firstRun.opened)
                firstRun.close()
        }
    }
    Connections {
        target: installer
        function onConfirmationPendingChanged() {
            if (installer.confirmationPending)
                dependencyDialog.open()
            else if (dependencyDialog.opened)
                dependencyDialog.close()
        }
    }

    // Single-key shortcuts go quiet while a path field has the keyboard.
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+,"; onActivated: win.section = 3 }
    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: win.section = 0 }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: win.section = 1 }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: win.section = 2 }
    Shortcut { sequence: "4"; enabled: !win.typing; onActivated: win.section = 3 }
    Shortcut { sequence: "5"; enabled: !win.typing; onActivated: win.section = 4 }
    Shortcut { sequence: "B"; enabled: win.section === 2 && !win.typing && !backupManager.busy; onActivated: backupsPage.backUpNow() }
    Shortcut { sequence: "A"; enabled: !win.typing; onActivated: aboutDialog.open() }
    Shortcut { sequence: "Space"; enabled: win.section === 0 && !win.typing; onActivated: browsePage.toggleCurrent() }
    Shortcut { sequence: "Space"; enabled: win.section === 1 && !win.typing; onActivated: installedPage.toggleUpdatesOnly() }
    // Enter and Escape have one explicit meaning while the dependency dialog
    // is up; the ordinary actions stay as they were when it is closed.
    Shortcut {
        sequence: "Return"
        enabled: win.dependencyDialogOpen || (!win.typing && (win.section === 0 || win.section === 1))
        onActivated: {
            if (win.dependencyDialogOpen) installer.confirmWithDependencies()
            else if (win.section === 0 && browsePage.selectedCount > 0) browsePage.installSelected()
            else if (win.section === 1) installedPage.updateAll()
        }
    }
    Shortcut { sequence: "Ctrl+R"; enabled: win.section === 0 || win.section === 1; onActivated: win.section === 1 ? installedPage.refresh() : browsePage.refresh() }
    Shortcut { sequence: "U"; enabled: win.section === 1 && !win.typing && !installer.running; onActivated: installedPage.updateCurrent() }
    Shortcut { sequence: "R"; enabled: win.section === 2 && !win.typing && !backupManager.busy; onActivated: backupsPage.refresh() }
    Shortcut { sequence: "Delete"; enabled: win.section === 1 && !win.typing && !installer.running; onActivated: installedPage.confirmRemoval() }
    Shortcut {
        sequence: "Escape"
        enabled: !win.typing || win.dependencyDialogOpen
        onActivated: {
            if (dependencyDialog.opened) installer.cancelConfirmation()
            else if (firstRun.opened) firstRun.close()
            else if (aboutDialog.opened) aboutDialog.close()
            else if (help.opened) help.close()
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            Rectangle {
                Layout.preferredWidth: 220
                Layout.fillHeight: true
                color: theme.colors.selection || theme.background

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 4

                    Label {
                        Layout.fillWidth: true
                        Layout.bottomMargin: 12
                        text: qsTr("MMO Addon Manager")
                        font.pixelSize: 17
                        font.bold: true
                        color: theme.accent
                        elide: Text.ElideRight
                    }

                    Repeater {
                        model: [
                            { name: qsTr("Browse"), key: "1" },
                            { name: qsTr("Installed"), key: "2" },
                            { name: qsTr("Backups"), key: "3" },
                            { name: qsTr("Settings"), key: "4" },
                            { name: qsTr("About"), key: "5" }
                        ]
                        delegate: Button {
                            id: sectionButton
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            flat: true
                            checked: win.section === index
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            onClicked: {
                                win.section = index
                                if (index === 4) aboutDialog.open()
                            }
                            contentItem: Label {
                                text: sectionButton.modelData.name + "    " + sectionButton.modelData.key
                                color: sectionButton.checked ? theme.accent : theme.foreground
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }

                    Item { Layout.fillHeight: true }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Press ? for shortcuts")
                        wrapMode: Text.Wrap
                        color: theme.colors.muted || theme.foreground
                        font.pixelSize: 12
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                Rectangle {
                    id: setupBanner
                    objectName: "setupBanner"
                    Layout.fillWidth: true
                    Layout.margins: 12
                    Layout.preferredHeight: notice.implicitHeight + 20
                    visible: !backend.setupComplete && win.firstRunDismissed
                    color: theme.colors.selection || theme.background
                    radius: Math.min(4, theme.radius)
                    Label {
                        id: notice
                        anchors.fill: parent
                        anchors.margins: 10
                        verticalAlignment: Text.AlignVCenter
                        wrapMode: Text.Wrap
                        color: theme.foreground
                        text: qsTr("Set the add-on folder and backup folder in Settings before managing add-ons.")
                    }
                }

                StackLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: win.section

                    // Browse: search, filter and install selected add-ons.
                    Item {
                        id: browsePage
                        property alias searchActive: browse.searchActive
                        property alias selectedCount: browse.selectedCount
                        function toggleCurrent() { browse.toggleCurrent() }
                        function installSelected() { browse.installSelected() }
                        function refresh() { browse.refresh() }
                        function focusSearch() { browse.focusSearch() }
                        function releaseFocus() { browse.releaseFocus() }

                        BrowseView {
                            id: browse
                            anchors.fill: parent
                            onOpenSettingsRequested: win.section = 3
                        }
                    }

                    // Installed: what lives in AddOns, its updates and removal.
                    Item {
                        id: installedPage
                        property alias searchActive: installed.searchActive
                        property alias dialogOpen: installed.dialogOpen
                        function focusSearch() { installed.focusSearch() }
                        function releaseFocus() { installed.releaseFocus() }
                        function refresh() { installed.refresh() }
                        function updateCurrent() { installed.updateCurrent() }
                        function updateAll() { installed.updateAll() }
                        function toggleUpdatesOnly() { installed.toggleUpdatesOnly() }
                        function confirmRemoval() { installed.confirmRemoval() }

                        InstalledView {
                            id: installed
                            anchors.fill: parent
                            onOpenSettingsRequested: win.section = 3
                        }
                    }

                    // Backups: SavedVariables snapshots and add-on backups.
                    Item {
                        id: backupsPage
                        property alias dialogOpen: backups.dialogOpen
                        function refresh() { backups.refresh() }
                        function backUpNow() { backups.backUpNow() }

                        BackupsView {
                            id: backups
                            anchors.fill: parent
                            onOpenSettingsRequested: win.section = 3
                        }
                    }

                    // Settings: paths, detected ESO folders, server and Save.
                    Item {
                        Flickable {
                            anchors.fill: parent
                            anchors.margins: 24
                            clip: true
                            contentWidth: width
                            contentHeight: settingsContent.implicitHeight

                            ColumnLayout {
                                id: settingsContent
                                width: parent.width
                                spacing: 14

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Settings")
                                    font.pixelSize: 28
                                    elide: Text.ElideRight
                                }

                                TextField {
                                    id: addonField
                                    objectName: "addonField"
                                    Layout.fillWidth: true
                                    placeholderText: qsTr("ESO add-on folder")
                                    text: backend.addonDir
                                    selectByMouse: true
                                    Material.roundedScale: theme.radius
                                    onTextEdited: backend.addonDir = text
                                    onAccepted: win.save()
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Button {
                                        text: qsTr("Browse…")
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.browseAddonDir()
                                    }
                                    Item { Layout.fillWidth: true }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    Layout.topMargin: 4
                                    text: qsTr("Detected locations")
                                    font.bold: true
                                }
                                Repeater {
                                    model: backend.candidates
                                    delegate: Button {
                                        id: candidateButton
                                        required property var modelData
                                        required property int index
                                        Layout.fillWidth: true
                                        flat: true
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.applyCandidate(index)
                                        contentItem: Label {
                                            text: candidateButton.modelData.label + " — " + candidateButton.modelData.addonDir
                                            elide: Text.ElideMiddle
                                            verticalAlignment: Text.AlignVCenter
                                            color: theme.foreground
                                        }
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: backend.candidates.length === 0
                                    text: qsTr("No ESO add-on folders were detected.")
                                    wrapMode: Text.Wrap
                                    color: theme.colors.muted || theme.foreground
                                }

                                TextField {
                                    id: backupField
                                    objectName: "backupField"
                                    Layout.fillWidth: true
                                    Layout.topMargin: 4
                                    placeholderText: qsTr("Backup folder")
                                    text: backend.backupDir
                                    selectByMouse: true
                                    Material.roundedScale: theme.radius
                                    onTextEdited: backend.backupDir = text
                                    onAccepted: win.save()
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Button {
                                        text: qsTr("Browse…")
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.browseBackupDir()
                                    }
                                    Item { Layout.fillWidth: true }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Server folder")
                                    font.bold: true
                                }
                                ComboBox {
                                    id: serverCombo
                                    objectName: "serverCombo"
                                    Layout.fillWidth: true
                                    model: [qsTr("live"), qsTr("liveeu")]
                                    currentIndex: backend.serverDir === "liveeu" ? 1 : 0
                                    onActivated: backend.serverDir = index === 1 ? "liveeu" : "live"
                                    Material.roundedScale: theme.radius
                                }

                                Button {
                                    id: saveButton
                                    objectName: "saveButton"
                                    Layout.topMargin: 4
                                    text: qsTr("Save")
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: theme.radius
                                    onClicked: win.save()
                                    contentItem: Label {
                                        text: saveButton.text
                                        font: saveButton.font
                                        color: theme.accent
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    text: backend.statusMessage
                                    visible: backend.statusMessage !== ""
                                    wrapMode: Text.Wrap
                                    color: theme.accent
                                }
                            }
                        }
                    }

                    // About.
                    Item {
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 32
                            spacing: 12
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("About")
                                font.pixelSize: 28
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: qsTr("MMO Addon Manager — developed by UriX3 · https://uritechlab.com · © 2026 · Apache-2.0")
                            }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Version %1").arg(Qt.application.version)
                                color: theme.colors.muted || theme.foreground
                            }
                            Button {
                                text: qsTr("About this app")
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: theme.radius
                                onClicked: aboutDialog.open()
                            }
                            Item { Layout.fillHeight: true }
                        }
                    }
                }
            }
        }
    }

    // Dependencies are only known after the archives have been unpacked into
    // staging. This dialog is the one point where the user decides whether to
    // include them; Enter accepts, Escape cancels, and declining still installs
    // the requested add-ons with an explicit warning.
    Dialog {
        id: dependencyDialog
        objectName: "dependencyDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        title: qsTr("Install dependencies?")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 560
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        property var deps: installer.pendingDependencies
        readonly property var installedDeps: deps.filter(function (dep) { return dep.state === "satisfied" })
        readonly property var toAddDeps: deps.filter(function (dep) {
            return dep.state === "missing" || dep.state === "outdated"
        })
        readonly property var unresolvedDeps: deps.filter(function (dep) { return dep.state === "unresolved" })

        onOpened: dependencyArea.forceActiveFocus()

        Flickable {
            id: dependencyArea
            implicitWidth: 500
            implicitHeight: Math.min(360, dependencyColumn.implicitHeight + 8)
            clip: true
            contentWidth: width
            contentHeight: dependencyColumn.implicitHeight
            // A modal popup receives the keys before window shortcuts do.
            Keys.onEscapePressed: installer.cancelConfirmation()
            Keys.onReturnPressed: installer.confirmWithDependencies()
            Keys.onEnterPressed: installer.confirmWithDependencies()
            ColumnLayout {
                id: dependencyColumn
                width: dependencyArea.width
                spacing: 8
                LayoutMirroring.enabled: win.rightToLeft
                LayoutMirroring.childrenInherit: true

                Label {
                    objectName: "dependencyIntro"
                    Layout.fillWidth: true
                    text: qsTr("These add-ons need other add-ons to work.")
                    wrapMode: Text.Wrap
                    color: theme.foreground
                }

                Label {
                    objectName: "dependencyInstalledHeading"
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    visible: dependencyDialog.installedDeps.length > 0
                    text: qsTr("Already installed")
                    font.bold: true
                    color: theme.accent
                }
                Repeater {
                    model: dependencyDialog.installedDeps
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 8
                        Label {
                            text: "✓"
                            color: theme.accent
                            font.bold: true
                        }
                        Label {
                            Layout.fillWidth: true
                            text: modelData.name + (modelData.author ? "  ·  " + modelData.author : "")
                                  + "  ·  " + qsTr("Needed by %1").arg(modelData.requiredBy)
                            elide: Text.ElideRight
                            color: theme.foreground
                            font.pixelSize: 13
                        }
                    }
                }

                Label {
                    objectName: "dependencyToAddHeading"
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    visible: dependencyDialog.toAddDeps.length > 0
                    text: qsTr("Will be added")
                    font.bold: true
                    color: theme.accent
                }
                Repeater {
                    model: dependencyDialog.toAddDeps
                    delegate: ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 1
                        Label {
                            Layout.fillWidth: true
                            text: modelData.name + (modelData.author ? "  ·  " + modelData.author : "")
                                  + (modelData.state === "outdated" ? "  ·  " + qsTr("Update") : "")
                            elide: Text.ElideRight
                            color: theme.foreground
                            font.pixelSize: 13
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Needed by %1").arg(modelData.requiredBy)
                            color: theme.colors.muted || theme.foreground
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                    }
                }

                Label {
                    objectName: "dependencyUnresolvedHeading"
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    visible: dependencyDialog.unresolvedDeps.length > 0
                    text: qsTr("Not found in the catalog")
                    font.bold: true
                    color: theme.colors.red || theme.foreground
                }
                Repeater {
                    model: dependencyDialog.unresolvedDeps
                    delegate: Label {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.name + "  ·  " + qsTr("Needed by %1").arg(modelData.requiredBy)
                        wrapMode: Text.Wrap
                        color: theme.colors.red || theme.foreground
                        font.pixelSize: 13
                    }
                }
            }
        }

        footer: RowLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Button {
                objectName: "dependencyCancelButton"
                text: qsTr("Cancel")
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: installer.cancelConfirmation()
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "dependencyDeclineButton"
                text: qsTr("Install without dependencies")
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: installer.confirmWithoutDependencies()
            }
            Button {
                id: dependencyConfirmButton
                objectName: "dependencyConfirmButton"
                text: qsTr("Install with dependencies")
                highlighted: true
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: installer.confirmWithDependencies()
                background: Rectangle {
                    color: theme.accent
                    radius: Math.min(4, theme.radius)
                }
                contentItem: Label {
                    text: dependencyConfirmButton.text
                    font: dependencyConfirmButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }

    // First launch: a modal gate that sends the user to Settings.
    Dialog {
        id: firstRun
        objectName: "firstRunDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Set up MMO Addon Manager")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 460
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        onClosed: win.firstRunDismissed = true

        Label {
            id: firstRunMessage
            objectName: "firstRunMessage"
            width: 410
            wrapMode: Text.Wrap
            LayoutMirroring.enabled: win.rightToLeft
            text: qsTr("Set the ESO add-on folder and your backup folder in Settings before using MMO Addon Manager.")
        }
        footer: RowLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Later")
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: firstRun.close()
            }
            Button {
                id: openSettingsButton
                objectName: "firstRunSettingsButton"
                text: qsTr("Open Settings")
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: {
                    firstRun.close()
                    win.section = 3
                }
                contentItem: Label {
                    text: openSettingsButton.text
                    font: openSettingsButton.font
                    color: theme.accent
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Repeater {
                model: [
                    { keys: "1–5", action: qsTr("Switch sections") },
                    { keys: "Space", action: qsTr("Toggle selection or the updates filter") },
                    { keys: "Return", action: qsTr("Install or update all add-ons") },
                    { keys: "U", action: qsTr("Update the selected add-on") },
                    { keys: "Delete", action: qsTr("Remove the selected add-on") },
                    { keys: "B", action: qsTr("Back up SavedVariables") },
                    { keys: "R", action: qsTr("Refresh backups") },
                    { keys: "Ctrl+R", action: qsTr("Refresh the catalog") },
                    { keys: "Ctrl+,", action: qsTr("Open Settings") },
                    { keys: "A", action: qsTr("About this app") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24
                    Label {
                        Layout.preferredWidth: 64
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }

    Dialog {
        id: aboutDialog
        objectName: "aboutDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: qsTr("About MMO Addon Manager")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 460
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        Label {
            objectName: "aboutText"
            width: 410
            wrapMode: Text.Wrap
            LayoutMirroring.enabled: win.rightToLeft
            text: qsTr("MMO Addon Manager — developed by UriX3 · https://uritechlab.com · © 2026 · Apache-2.0")
        }
        Label {
            objectName: "aboutVersion"
            LayoutMirroring.enabled: win.rightToLeft
            text: qsTr("Version %1").arg(Qt.application.version)
            color: theme.colors.muted || theme.foreground
        }
        footer: RowLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Button {
                text: qsTr("Open website")
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: backend.openWebsite()
            }
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Close")
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: aboutDialog.close()
            }
        }
    }
}
