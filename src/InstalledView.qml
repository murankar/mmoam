import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// What is on disk in AddOns, joined with the catalog. Search, update and
// removal are user actions only; all state lives in C++.
Item {
    id: installed
    objectName: "installedView"

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property alias searchActive: searchField.activeFocus
    property bool updatesOnly: false
    property bool lastRunExpanded: true
    readonly property bool dialogOpen: confirmRemove.opened || blockRemove.opened || orphanCleanup.opened
                                       || updateDataConfirm.opened || updateDataConsole.opened
    // Context property in the app; tests may inject a fake or omit it.
    readonly property var dataRunner: (typeof dataScriptRunner !== "undefined" && dataScriptRunner !== null)
                                      ? dataScriptRunner : null
    // Reading addons makes the binding follow the model's change signal.
    readonly property var rows: {
        const snapshot = installedModel.addons
        return installedModel.search(searchField.text, updatesOnly)
    }

    signal openSettingsRequested()

    function focusSearch() { searchField.forceActiveFocus() }
    function releaseFocus() { searchField.focus = false }
    function refresh() { installedModel.refresh() }
    function toggleUpdatesOnly() { updatesOnly = !updatesOnly }
    function updateAll() {
        if (!installer.running)
            installedModel.updateAll()
    }

    function currentKey() {
        if (list.currentIndex >= 0 && list.currentIndex < rows.length)
            return rows[list.currentIndex].key
        return rows.length > 0 ? rows[0].key : ""
    }

    function titleFor(key) {
        for (let i = 0; i < rows.length; ++i)
            if (rows[i].key === key)
                return rows[i].title
        return key
    }

    function updateCurrent() {
        const key = currentKey()
        if (key !== "" && !installer.running)
            installedModel.update(key)
    }

    function showConfirmDialog() { confirmRemoval(currentKey()) }

    function openDetails(key) {
        if (key === "")
            return
        for (let i = 0; i < rows.length; ++i)
            if (rows[i].key === key) {
                addonDetails.openInstalled(rows[i], rows[i].description || "")
                return
            }
    }

    function openCurrentDetails() {
        const key = currentKey()
        if (key !== "")
            installed.openDetails(key)
    }

    function closeDetails() {
        addonDetails.close()
        list.forceActiveFocus()
    }

    function focusList() { list.forceActiveFocus() }

    function stateLabel(state) {
        if (state === "done") return qsTr("done")
        if (state === "failed") return qsTr("failed")
        if (state === "skipped") return qsTr("skipped")
        if (state === "cancelled") return qsTr("cancelled")
        return state
    }

    property var pendingCheck: ({})
    property string pendingKey: ""
    property string removalRequest: ""
    property bool orphanPreviewRequest: false

    onOrphanPreviewRequestChanged: {
        if (orphanPreviewRequest) {
            showOrphanPreview()
            orphanPreviewRequest = false
        }
    }

    onRemovalRequestChanged: {
        if (removalRequest !== "") {
            confirmRemoval(removalRequest)
            removalRequest = ""
        }
    }

    Connections {
        target: installedModel
        function onDependencyNoticeChanged() {
            if (installedModel.dependencyNotice !== "") {
                dependencyNoticeToast.open()
                dependencyNoticeTimer.restart()
            } else {
                dependencyNoticeToast.close()
                dependencyNoticeTimer.stop()
            }
        }
    }

    function confirmRemoval(key) {
        if (key === undefined)
            key = currentKey()
        if (key === "" || installer.running)
            return
        const check = installedModel.removalCheck(key)
        installed.pendingKey = key
        installed.pendingCheck = check
        list.currentIndex = -1
        for (let i = 0; i < rows.length; ++i)
            if (rows[i].key === key)
                list.currentIndex = i
        // A hard block has no override: nothing is backed up or deleted.
        if (check.blocked) {
            blockRemove.dependents = (check.dependents || []).join(", ")
            blockRemove.removeTitle = installed.titleFor(key)
            blockRemove.open()
            return
        }
        confirmRemove.removeKey = key
        confirmRemove.removeTitle = installed.titleFor(key)
        confirmRemove.open()
    }

    function confirmUpdateData(row) {
        if (!row || !row.dataScript || row.dataScript === "")
            return
        updateDataConfirm.scriptPath = row.dataScript
        updateDataConfirm.addonTitle = row.title
        updateDataConfirm.folders = row.folders || [row.folder]
        updateDataConfirm.open()
    }

    function runUpdateData() {
        updateDataConfirm.close()
        if (!installed.dataRunner)
            return
        installed.dataRunner.run(updateDataConfirm.scriptPath, backend.addonDir, backend.backupDir,
                                 updateDataConfirm.folders)
        updateDataConsole.open()
    }

    function finishRemoval() {
        const key = confirmRemove.removeKey
        if (key !== "" && installedModel.remove(key)) {
            const orphans = installed.pendingCheck.orphans || []
            if (orphans.length > 0) {
                orphanCleanup.orphans = orphans
                orphanCleanup.open()
            }
        }
    }

    function orphanTitles() {
        return (orphanCleanup.orphans || []).map(function (row) { return row.title })
    }

    // Preview hooks for the offscreen look harness; they only open dialogs
    // with sample text and never touch the user's add-ons.
    function showBlockPreview() {
        blockRemove.removeTitle = "SkyUI"
        blockRemove.dependents = "Consumer, Dressing Room"
        blockRemove.open()
    }
    function showOrphanPreview() {
        orphanCleanup.orphans = [
            { key: "LibA", title: "LibA", folders: ["LibA"] },
            { key: "LibStub", title: "LibStub", folders: ["LibStub"] }
        ]
        orphanCleanup.open()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label {
                text: qsTr("Installed add-ons")
                font.pixelSize: 26
                font.bold: true
                elide: Text.ElideRight
            }
            Item { Layout.fillWidth: true }
            Label {
                objectName: "installedSummary"
                text: qsTr("%1 installed · %2 updates").arg(installedModel.count).arg(installedModel.updatesAvailable)
                color: theme.colors.muted || theme.foreground
                elide: Text.ElideRight
            }
            Button {
                id: refreshButton
                objectName: "refreshInstalledButton"
                text: qsTr("Refresh")
                enabled: !installer.running
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: installed.refresh()
            }
        }

        // Setup warning: Installed explains what to do instead of failing.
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
                    text: qsTr("Set your add-on folder in Settings before installing add-ons.")
                    wrapMode: Text.Wrap
                    color: theme.foreground
                }
                Button {
                    text: qsTr("Open Settings")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: installed.openSettingsRequested()
                }
            }
        }

        Label {
            objectName: "installedStatus"
            Layout.fillWidth: true
            visible: installedModel.statusMessage !== ""
            text: installedModel.statusMessage
            wrapMode: Text.Wrap
            color: theme.accent
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            TextField {
                id: searchField
                objectName: "installedSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search installed add-ons")
                selectByMouse: true
                Material.roundedScale: theme.radius
            }
            CheckBox {
                id: updatesOnlyBox
                objectName: "updatesOnlyBox"
                text: qsTr("Updates only")
                checked: installed.updatesOnly
                onToggled: installed.updatesOnly = checked
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
            }
            Button {
                id: updateAllButton
                objectName: "updateAllButton"
                text: qsTr("Update all (%1)").arg(installedModel.updatesAvailable)
                enabled: installedModel.updatesAvailable > 0 && !installer.running && backend.setupComplete
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: installed.updateAll()
                contentItem: Label {
                    text: updateAllButton.text
                    font: updateAllButton.font
                    color: updateAllButton.enabled ? theme.accent : theme.colors.muted || theme.foreground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: installer.running
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: qsTr("Installing %1 of %2: %3").arg(installer.completed + 1).arg(installer.total).arg(installer.currentName)
                elide: Text.ElideMiddle
            }
            ProgressBar {
                Layout.preferredWidth: 180
                value: installer.total > 0 ? installer.completed / installer.total : 0
                Material.roundedScale: theme.radius
            }
        }

        Label {
            objectName: "installerWarning"
            Layout.fillWidth: true
            visible: installer.warning !== ""
            text: installer.warning
            wrapMode: Text.Wrap
            color: theme.colors.red || theme.foreground
        }

        Label {
            objectName: "installedError"
            Layout.fillWidth: true
            visible: installer.error !== ""
            text: installer.error
            wrapMode: Text.Wrap
            color: theme.colors.red || theme.foreground
        }

        // Diagnostics for the last install/update run; collapsed by default
        // would hide failures, so open until the user folds it away.
        ColumnLayout {
            objectName: "installedLastRun"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            visible: installer.lastRunResults.length > 0
            spacing: 4

            Button {
                id: lastRunToggle
                objectName: "installedLastRunToggle"
                text: qsTr("Last run") + (installed.lastRunExpanded ? " ▾" : " ▸")
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: installed.lastRunExpanded = !installed.lastRunExpanded
                contentItem: Label {
                    text: lastRunToggle.text
                    font.bold: true
                    color: theme.accent
                    horizontalAlignment: Text.AlignLeft
                    verticalAlignment: Text.AlignVCenter
                }
            }

            Flickable {
                id: lastRunScroll
                visible: installed.lastRunExpanded
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: Math.min(150, lastRunColumn.implicitHeight)
                contentWidth: width
                contentHeight: lastRunColumn.implicitHeight
                clip: true
                ScrollBar.vertical: ScrollBar {
                    objectName: "installedLastRunScrollBar"
                    policy: ScrollBar.AsNeeded
                }

                ColumnLayout {
                    id: lastRunColumn
                    width: lastRunScroll.width
                    spacing: 3

                    Repeater {
                        model: installer.lastRunResults
                        delegate: ColumnLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 1
                            clip: true

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 8
                                clip: true
                                Label {
                                    objectName: "installedLastRunName"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: modelData.name || ""
                                    elide: Text.ElideRight
                                    color: theme.foreground
                                }
                                Label {
                                    objectName: "installedLastRunState"
                                    text: installed.stateLabel(modelData.state)
                                    color: modelData.state === "failed"
                                           ? (theme.colors.red || theme.foreground)
                                           : (theme.colors.muted || theme.foreground)
                                    font.pixelSize: 12
                                }
                            }
                            Label {
                                objectName: "installedLastRunError"
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                visible: (modelData.error || "") !== ""
                                text: modelData.error || ""
                                elide: Text.ElideRight
                                color: theme.colors.red || theme.foreground
                                font.pixelSize: 12
                            }
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            ListView {
                id: list
                objectName: "installedList"
                Layout.preferredWidth: 360
                Layout.minimumWidth: 170
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: installed.rows
                spacing: 8
                currentIndex: -1
                ScrollBar.vertical: ScrollBar {
                    objectName: "installedListScrollBar"
                    policy: ScrollBar.AsNeeded
                }
                Keys.onReturnPressed: installed.openDetails(installed.currentKey())
                Keys.onUpPressed: {
                    list.decrementCurrentIndex()
                    if (addonDetails.open)
                        installed.openDetails(installed.currentKey())
                }
                Keys.onDownPressed: {
                    list.incrementCurrentIndex()
                    if (addonDetails.open)
                        installed.openDetails(installed.currentKey())
                }
                delegate: Item {
                    id: row
                    objectName: "installedRow"
                    required property var modelData
                    required property int index
                    property bool hovered: installedRowHover.hovered
                    width: ListView.view.width
                    height: 112

                    HoverHandler {
                        id: installedRowHover
                    }

                    MouseArea {
                        objectName: "installedRowArea"
                        anchors.fill: parent
                        preventStealing: true
                        onClicked: {
                            list.currentIndex = row.index
                            list.forceActiveFocus()
                            installed.openDetails(row.modelData.key)
                        }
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
                    Rectangle {
                        anchors.fill: parent
                        color: ListView.isCurrentItem ? theme.colors.selection || theme.background : "transparent"
                        radius: Math.min(4, theme.radius)
                    }

                    ColumnLayout {
                        anchors.left: parent.left
                        anchors.leftMargin: 10
                        anchors.right: versionLabel.left
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 3
                        Label {
                            objectName: "installedRowTitle"
                            Layout.fillWidth: true
                            text: row.modelData.title
                            font.bold: true
                            elide: Text.ElideRight
                            color: row.hovered ? theme.accent : theme.foreground
                        }
                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.author + "  ·  " + row.modelData.folder
                                  + (row.modelData.folders.length > 1 ? "  ·  +" + (row.modelData.folders.length - 1) : "")
                            elide: Text.ElideMiddle
                            color: theme.colors.light_foreground || theme.foreground
                            font.pixelSize: 12
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                visible: row.modelData.isLibrary
                                text: qsTr("Library")
                                color: theme.accent
                                font.pixelSize: 12
                            }
                            Label {
                                visible: row.modelData.unknown
                                text: qsTr("Unknown")
                                color: theme.colors.muted || theme.foreground
                                font.pixelSize: 12
                            }
                            Label {
                                objectName: "noManifestLabel"
                                visible: row.modelData.invalid && !row.modelData.hasManifest
                                text: qsTr("No manifest")
                                color: theme.colors.muted || theme.foreground
                                font.pixelSize: 12
                            }
                            Label {
                                objectName: "invalidManifestLabel"
                                visible: row.modelData.invalid && row.modelData.hasManifest
                                text: qsTr("Invalid manifest")
                                color: theme.colors.red || theme.foreground
                                font.pixelSize: 12
                            }
                            Label {
                                objectName: "missingDependencyBadge"
                                Layout.fillWidth: true
                                visible: row.modelData.missingDependencies.length > 0
                                text: row.modelData.missingDependencyUids.length > 0
                                      ? qsTr("Missing dependency: %1").arg(row.modelData.missingDependencies[0])
                                      : qsTr("Not in catalog: %1").arg(row.modelData.missingDependencies[0])
                                elide: Text.ElideRight
                                color: row.modelData.missingDependencyUids.length > 0
                                       ? (theme.colors.red || theme.foreground)
                                       : (theme.colors.yellow || theme.colors.orange || theme.foreground)
                                font.pixelSize: 12
                                font.bold: true
                            }
                            Button {
                                id: installDependenciesButton
                                objectName: "installDependenciesButton"
                                visible: row.modelData.missingDependencies.length > 0
                                enabled: !installer.running
                                text: qsTr("Install dependencies")
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: theme.radius
                                onClicked: installedModel.installDependencies(row.modelData.key)
                                contentItem: Label {
                                    text: installDependenciesButton.text
                                    font: installDependenciesButton.font
                                    color: theme.accent
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                        }
                    }

                    Label {
                        id: versionLabel
                        objectName: "versionLabel"
                        anchors.right: updateButton.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        horizontalAlignment: Text.AlignRight
                        text: row.modelData.updateAvailable
                              ? row.modelData.installedVersion + " → " + row.modelData.availableVersion
                              : (row.modelData.installedVersion !== ""
                                 ? "v" + row.modelData.installedVersion : qsTr("Unknown version"))
                        color: row.modelData.updateAvailable ? theme.accent : theme.colors.light_foreground || theme.foreground
                        font.bold: row.modelData.updateAvailable
                        elide: Text.ElideRight
                    }
                    Button {
                        id: updateDataButton
                        objectName: "updateDataButton"
                        anchors.right: removeButton.left
                        anchors.rightMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        visible: (row.modelData.dataScript || "") !== ""
                        enabled: !installer.running
                                 && row.modelData.dataScriptRunnable
                                 && !(installed.dataRunner && installed.dataRunner.running)
                        width: Math.min(implicitWidth, 120)
                        text: qsTr("Update Data")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        ToolTip.visible: hovered && !row.modelData.dataScriptRunnable
                        ToolTip.text: qsTr("This add-on only ships a Windows script.")
                        onClicked: installed.confirmUpdateData(row.modelData)
                        contentItem: Label {
                            text: updateDataButton.text
                            font: updateDataButton.font
                            color: updateDataButton.enabled ? theme.accent : theme.colors.muted || theme.foreground
                            elide: Text.ElideRight
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    Button {
                        id: updateButton
                        objectName: "updateButton"
                        anchors.right: updateDataButton.visible ? updateDataButton.left : removeButton.left
                        anchors.rightMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        visible: row.modelData.updateAvailable
                        enabled: !installer.running
                        text: qsTr("Update")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: installedModel.update(row.modelData.key)
                        contentItem: Label {
                            text: updateButton.text
                            font: updateButton.font
                            color: theme.accent
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    Button {
                        id: removeButton
                        objectName: "removeButton"
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        enabled: !installer.running
                        text: qsTr("Remove")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: installed.confirmRemoval(row.modelData.key)
                    }
                }
            }

            AddonDetailsPane {
                id: installedDetailsPane
                objectName: "installedDetailsPane"
                Layout.preferredWidth: 300
                Layout.minimumWidth: 190
                Layout.maximumWidth: 420
                Layout.fillWidth: true
                Layout.fillHeight: true
                mode: 1
                onRemoveRequested: installed.confirmRemoval(addonDetails.detailKey)
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.fillHeight: installed.rows.length === 0 && backend.setupComplete
            visible: installed.rows.length === 0 && backend.setupComplete
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: installedModel.count === 0 ? qsTr("No add-ons installed — browse the catalog") : qsTr("No add-ons match your search.")
            color: theme.colors.muted || theme.foreground
            wrapMode: Text.Wrap
        }
    }

    // A themed confirmation: folders are backed up before they are removed,
    // and SavedVariables stay where they are for M5.
    Dialog {
        id: confirmRemove
        objectName: "confirmRemoveDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Remove add-on?")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 460
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        property string removeKey: ""
        property string removeTitle: ""

        onAccepted: installed.finishRemoval()

        Label {
            objectName: "confirmRemoveMessage"
            width: 400
            wrapMode: Text.Wrap
            LayoutMirroring.enabled: installed.rightToLeft
            text: qsTr("Back up and remove %1? The add-on folders are copied into the backup folder first, then removed from AddOns. SavedVariables are left untouched.").arg(confirmRemove.removeTitle)
        }
        footer: Item {
            implicitHeight: confirmRemoveFooter.implicitHeight + 20
            RowLayout {
                id: confirmRemoveFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                LayoutMirroring.enabled: installed.rightToLeft
                LayoutMirroring.childrenInherit: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: confirmRemove.close()
                }
                Button {
                    id: confirmButton
                    objectName: "confirmRemoveButton"
                    text: qsTr("Remove")
                    highlighted: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: confirmRemove.accept()
                    // A popup does not inherit the window's Material accent, so
                    // paint the emphasized action with the theme explicitly.
                    background: Rectangle {
                        color: theme.accent
                        radius: Math.min(4, theme.radius)
                    }
                    contentItem: Label {
                        text: confirmButton.text
                        font: confirmButton.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    // A hard block: the add-on is needed by something else, so no override is
    // offered and nothing changes when the dialog is dismissed.
    Dialog {
        id: blockRemove
        objectName: "blockRemoveDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Cannot remove this add-on")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 460
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        property string dependents: ""
        property string removeTitle: ""

        Label {
            objectName: "blockRemoveMessage"
            width: 400
            wrapMode: Text.Wrap
            LayoutMirroring.enabled: installed.rightToLeft
            text: qsTr("%1 is required by %2. Remove the dependent add-ons first; nothing was changed.").arg(blockRemove.removeTitle).arg(blockRemove.dependents)
        }
        footer: Item {
            implicitHeight: blockRemoveFooter.implicitHeight + 20
            RowLayout {
                id: blockRemoveFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                LayoutMirroring.enabled: installed.rightToLeft
                LayoutMirroring.childrenInherit: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Close")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: blockRemove.close()
                }
            }
        }
    }

    // After a removal, libraries that nothing else needs are offered up. The
    // offer is explicit: keep leaves them installed, remove backs each up.
    Dialog {
        id: orphanCleanup
        objectName: "orphanLibrariesDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Unneeded libraries")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 460
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        property var orphans: []

        Label {
            objectName: "orphanMessage"
            width: 400
            wrapMode: Text.Wrap
            LayoutMirroring.enabled: installed.rightToLeft
            text: qsTr("These libraries are no longer needed: %1.").arg(installed.orphanTitles().join(", "))
        }
        footer: Item {
            implicitHeight: orphanCleanupFooter.implicitHeight + 20
            RowLayout {
                id: orphanCleanupFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                LayoutMirroring.enabled: installed.rightToLeft
                LayoutMirroring.childrenInherit: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Keep them")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: {
                        installedModel.keepLibraries(installed.orphanTitles())
                        orphanCleanup.close()
                    }
                }
                Button {
                    id: removeOrphansButton
                    objectName: "removeOrphansButton"
                    text: qsTr("Remove them too")
                    highlighted: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: {
                        const keys = (orphanCleanup.orphans || []).map(function (row) { return row.key })
                        installedModel.removeMany(keys)
                        orphanCleanup.close()
                    }
                    background: Rectangle { color: theme.accent; radius: Math.min(4, theme.radius) }
                    contentItem: Label {
                        text: removeOrphansButton.text
                        font: removeOrphansButton.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    // Running an add-on's own data-update script is explicit: the user sees
    // which script will run and that its data may be replaced. The runner
    // snapshots the folders first and refuses while ESO is open.
    Dialog {
        id: updateDataConfirm
        objectName: "updateDataConfirmDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Run script?")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 460
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        property string scriptPath: ""
        property string addonTitle: ""
        property var folders: []

        Label {
            objectName: "updateDataConfirmMessage"
            width: 400
            wrapMode: Text.Wrap
            LayoutMirroring.enabled: installed.rightToLeft
            text: qsTr("Run %1? This runs the add-on's own script and may replace its data. A copy of the add-on folders is saved to the backup folder first.").arg(updateDataConfirm.scriptPath)
        }
        footer: Item {
            implicitHeight: updateDataConfirmFooter.implicitHeight + 20
            RowLayout {
                id: updateDataConfirmFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                LayoutMirroring.enabled: installed.rightToLeft
                LayoutMirroring.childrenInherit: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: updateDataConfirm.close()
                }
                Button {
                    id: updateDataRunButton
                    objectName: "updateDataRunButton"
                    text: qsTr("Run")
                    highlighted: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: installed.runUpdateData()
                    background: Rectangle { color: theme.accent; radius: Math.min(4, theme.radius) }
                    contentItem: Label {
                        text: updateDataRunButton.text
                        font: updateDataRunButton.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    Dialog {
        id: updateDataConsole
        objectName: "updateDataConsoleDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Update Data")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 620
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        readonly property bool scriptRunning: installed.dataRunner ? installed.dataRunner.running : false
        readonly property string scriptError: installed.dataRunner ? installed.dataRunner.error : ""

        ColumnLayout {
            width: 560
            spacing: 8
            RowLayout {
                visible: updateDataConsole.scriptRunning
                spacing: 8
                BusyIndicator {
                    objectName: "updateDataBusy"
                    running: updateDataConsole.scriptRunning
                    Layout.preferredWidth: 26
                    Layout.preferredHeight: 26
                }
                Label {
                    objectName: "updateDataRunningLabel"
                    text: qsTr("Running…")
                    color: theme.colors.muted || theme.foreground
                }
            }
            Label {
                objectName: "updateDataError"
                Layout.fillWidth: true
                visible: updateDataConsole.scriptError !== ""
                text: updateDataConsole.scriptError
                wrapMode: Text.Wrap
                color: theme.colors.red || theme.foreground
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 280
                clip: true
                TextArea {
                    objectName: "updateDataOutput"
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextArea.NoWrap
                    font.family: "monospace"
                    text: installed.dataRunner ? installed.dataRunner.output : ""
                }
            }
        }
        footer: Item {
            implicitHeight: updateDataConsoleFooter.implicitHeight + 20
            RowLayout {
                id: updateDataConsoleFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                LayoutMirroring.enabled: installed.rightToLeft
                LayoutMirroring.childrenInherit: true
                Item { Layout.fillWidth: true }
                Button {
                    id: updateDataCancelButton
                    objectName: "updateDataCancelButton"
                    text: updateDataConsole.scriptRunning ? qsTr("Cancel") : qsTr("Close")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: {
                        if (updateDataConsole.scriptRunning) {
                            if (installed.dataRunner)
                                installed.dataRunner.cancel()
                        } else {
                            updateDataConsole.close()
                        }
                    }
                }
            }
        }
    }

    // A small, non-modal notice: unknown catalog dependencies are skipped, not
    // treated as an error. The timer hides it and clears the model's notice.
    Popup {
        id: dependencyNoticeToast
        objectName: "dependencyNoticeToast"
        anchors.centerIn: Overlay.overlay
        modal: false
        focus: false
        closePolicy: Popup.NoAutoClose
        padding: 16
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.yellow || theme.accent
            radius: theme.radius
        }
        Label {
            objectName: "dependencyNoticeText"
            width: 360
            text: installedModel.dependencyNotice
            color: theme.colors.yellow || theme.foreground
            wrapMode: Text.Wrap
        }
        Timer {
            id: dependencyNoticeTimer
            interval: 5000
            repeat: false
            onTriggered: installedModel.clearDependencyNotice()
        }
    }
}
