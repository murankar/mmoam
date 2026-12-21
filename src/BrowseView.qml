import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The catalog browser: search, filter, multi-select and install. All state
// lives in C++; this file only lays it out and reacts to keys and clicks.
Item {
    id: browse
    objectName: "browseView"

    property var selected: []
    property int installedFilter: 0
    property bool searchActive: searchField.activeFocus
    // The count and the install list both exclude already-installed rows, so
    // a stale selection can never become a double install.
    readonly property var selectable: selected.filter(function (uid) { return !browse.isInstalledRow(uid) })
    readonly property int selectedCount: selectable.length
    // Reading addons makes the binding follow the catalog's change signal:
    // search() runs in C++, so QML cannot see which members it reads.
    readonly property var results: {
        const snapshot = addonIndex.addons
        return addonIndex.search(searchField.text, categoryCombo.currentValue || "", installedFilter)
    }

    signal openSettingsRequested()

    function toggle(uid) {
        if (browse.isInstalledRow(uid))
            return
        const next = selected.indexOf(uid) === -1 ? selected.concat([uid]) : selected.filter(function (u) { return u !== uid })
        selected = next
    }

    function stateOf(uid) {
        const items = installer.items
        for (let i = 0; i < items.length; ++i)
            if (items[i].uid === uid)
                return items[i]
        return null
    }

    function stateLabel(state) {
        switch (state) {
        case "queued": return qsTr("Queued")
        case "downloading": return qsTr("Downloading")
        case "verifying": return qsTr("Verifying")
        case "extracting": return qsTr("Extracting")
        case "staged": return qsTr("Staged")
        case "skipped": return qsTr("Skipped")
        case "cancelled": return qsTr("Cancelled")
        case "done": return qsTr("Done")
        case "failed": return qsTr("Failed")
        default: return ""
        }
    }

    function currentUid() {
        return list.currentIndex >= 0 && list.currentIndex < results.length ? results[list.currentIndex].uid : ""
    }

    function toggleCurrent() {
        const uid = browse.currentUid()
        if (uid !== "")
            browse.toggle(uid)
    }

    function installSelected() {
        if (backend.setupComplete && selectable.length > 0 && !installer.running)
            installer.install(selectable)
    }

    function refresh() {
        addonIndex.refresh()
    }

    function focusSearch() {
        searchField.forceActiveFocus()
    }

    function focusContent() { searchField.forceActiveFocus() }

    // An installed row is never selectable or installable again.
    function isInstalledRow(uid) {
        for (let i = 0; i < results.length; ++i)
            if (results[i].uid === uid)
                return results[i].installed === true
        return installer.isInstalledUid(uid)
    }

    function releaseFocus() {
        searchField.focus = false
    }

    function openDetails(uid) {
        if (uid === "")
            return
        addonDetails.openCatalog(uid, addonIndex.addonFor(uid))
    }

    function openCurrentDetails() {
        if (list.currentIndex < 0 && list.count > 0)
            list.currentIndex = 0
        browse.openDetails(browse.currentUid())
    }

    function closeDetails() {
        addonDetails.close()
        list.forceActiveFocus()
    }

    function focusList() { list.forceActiveFocus() }
    function showDetailsPreview() { addonDetails.showPreview("") }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label {
                text: qsTr("Browse add-ons")
                font.pixelSize: 26
                font.bold: true
                elide: Text.ElideRight
            }
            Item { Layout.fillWidth: true }
            Label {
                objectName: "lastUpdatedLabel"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: qsTr("Last refreshed: %1").arg(addonIndex.lastUpdated !== "" ? addonIndex.lastUpdated : qsTr("never"))
                color: theme.colors.muted || theme.foreground
                elide: Text.ElideRight
            }
            Button {
                id: refreshButton
                objectName: "refreshButton"
                // Let the button size itself from its label: a fixed width
                // clipped the word to "Ref...".
                Layout.minimumWidth: 96
                Layout.preferredWidth: Math.max(implicitWidth, 96)
                text: qsTr("Refresh")
                enabled: !addonIndex.refreshing
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: browse.refresh()
            }
        }

        // Setup warning: Browse explains what to do instead of failing.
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
                    onClicked: browse.openSettingsRequested()
                }
            }
        }

        Label {
            objectName: "catalogError"
            Layout.fillWidth: true
            visible: addonIndex.error !== ""
            text: addonIndex.error
            wrapMode: Text.Wrap
            color: theme.colors.red || theme.foreground
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            TextField {
                id: searchField
                objectName: "searchField"
                Layout.fillWidth: true
                placeholderText: qsTr("Search by name or author")
                selectByMouse: true
                Material.roundedScale: theme.radius
                onTextEdited: addonIndex.refreshIfStale()
                onAccepted: browse.installSelected()
            }
            ComboBox {
                id: categoryCombo
                objectName: "categoryCombo"
                Layout.preferredWidth: Math.min(200, Math.max(120, parent.width * 0.25))
                model: [{ id: "", title: qsTr("All categories") }].concat(addonIndex.categories)
                textRole: "title"
                valueRole: "id"
                Material.roundedScale: theme.radius
            }
            ComboBox {
                id: filterCombo
                objectName: "filterCombo"
                Layout.preferredWidth: Math.min(160, Math.max(110, parent.width * 0.22))
                model: [qsTr("All add-ons"), qsTr("Installed only"), qsTr("Not installed")]
                currentIndex: browse.installedFilter
                onActivated: browse.installedFilter = index
                Material.roundedScale: theme.radius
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
            objectName: "installerError"
            Layout.fillWidth: true
            visible: installer.error !== ""
            text: installer.error
            wrapMode: Text.Wrap
            color: theme.colors.red || theme.foreground
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            ListView {
                id: list
                objectName: "addonList"
                Layout.preferredWidth: 360
                Layout.minimumWidth: 170
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: browse.results
                spacing: 8
                currentIndex: -1
                ScrollBar.vertical: ScrollBar {
                    objectName: "browseListScrollBar"
                    policy: ScrollBar.AsNeeded
                }
                Keys.onReturnPressed: browse.openDetails(browse.currentUid())
                Keys.onUpPressed: {
                    list.decrementCurrentIndex()
                    if (addonDetails.open)
                        browse.openDetails(browse.currentUid())
                }
                Keys.onDownPressed: {
                    list.incrementCurrentIndex()
                    if (addonDetails.open)
                        browse.openDetails(browse.currentUid())
                }
                delegate: Item {
                    id: browseRow
                    objectName: "addonRow"
                    required property var modelData
                    required property int index
                    property bool hovered: browseRowHover.hovered
                    width: ListView.view.width
                    height: 76

                    HoverHandler {
                        id: browseRowHover
                    }

                    MouseArea {
                        objectName: "addonRowArea"
                        anchors.fill: parent
                        preventStealing: true
                        onClicked: {
                            list.currentIndex = index
                            list.forceActiveFocus()
                            browse.openDetails(modelData.uid)
                        }
                    }

                    // A separator makes two stacked rows readable at a glance.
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

                    CheckBox {
                        id: check
                        objectName: "addonCheck"
                        anchors.left: parent.left
                        anchors.leftMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        visible: !modelData.installed
                        enabled: !modelData.installed
                        checked: browse.selected.indexOf(modelData.uid) !== -1
                        onClicked: {
                            list.currentIndex = index
                            browse.toggle(modelData.uid)
                        }
                        Material.roundedScale: theme.radius
                    }

                    ColumnLayout {
                        anchors.left: check.right
                        anchors.leftMargin: check.visible ? 8 : 0
                        anchors.right: badge.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 2
                        Label {
                            objectName: "addonTitle"
                            Layout.fillWidth: true
                            text: modelData.name
                            color: browseRow.hovered ? theme.accent : theme.foreground
                            elide: Text.ElideRight
                            font.bold: true
                        }
                        Label {
                            Layout.fillWidth: true
                            text: modelData.author + "  ·  v" + modelData.version + "  ·  " + modelData.category
                            elide: Text.ElideRight
                            color: theme.colors.light_foreground || theme.foreground
                            font.pixelSize: 12
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("%1 downloads · %2 this month").arg(translator.language ? modelData.downloads.toLocaleString(Qt.locale(), "f", 0) : modelData.downloads)
                                      .arg(translator.language ? modelData.monthly.toLocaleString(Qt.locale(), "f", 0) : modelData.monthly)
                            elide: Text.ElideRight
                            color: theme.colors.light_foreground || theme.foreground
                            font.pixelSize: 12
                        }
                    }

                    Label {
                        id: badge
                        objectName: "installedBadge"
                        anchors.right: parent.right
                        anchors.rightMargin: 12
                        anchors.top: parent.top
                        anchors.topMargin: 8
                        visible: modelData.installed
                        text: qsTr("Installed")
                        color: theme.accent
                        font.bold: true
                        font.pixelSize: 12
                    }
                    Label {
                        objectName: "itemStatus"
                        anchors.right: parent.right
                        anchors.rightMargin: 12
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 8
                        text: {
                            const job = browse.stateOf(modelData.uid)
                            return job ? browse.stateLabel(job.state) : ""
                        }
                        color: {
                            const job = browse.stateOf(modelData.uid)
                            return job && job.error ? (theme.colors.red || theme.foreground) : theme.foreground
                        }
                        font.pixelSize: 12
                        elide: Text.ElideRight
                        ToolTip.text: {
                            const job = browse.stateOf(modelData.uid)
                            return job && job.error ? job.error : ""
                        }
                        ToolTip.visible: ToolTip.text !== ""
                    }
                }
            }

            AddonDetailsPane {
                id: browseDetailsPane
                objectName: "browseDetailsPane"
                Layout.preferredWidth: 300
                Layout.minimumWidth: 190
                Layout.maximumWidth: 420
                Layout.fillWidth: true
                Layout.fillHeight: true
                mode: 0
            }
        }

        Label {
            Layout.fillWidth: true
            visible: browse.results.length === 0 && !addonIndex.loading
            text: addonIndex.error !== "" ? qsTr("No add-ons to show.") : qsTr("No add-ons match your search.")
            color: theme.colors.muted || theme.foreground
            wrapMode: Text.Wrap
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Button {
                id: installButton
                objectName: "installSelectedButton"
                text: qsTr("Install selected (%1)").arg(browse.selectedCount)
                enabled: backend.setupComplete && browse.selectedCount > 0 && !installer.running
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: browse.installSelected()
                contentItem: Label {
                    text: installButton.text
                    font: installButton.font
                    color: installButton.enabled ? theme.accent : theme.colors.muted || theme.foreground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Button {
                text: qsTr("Clear selection")
                enabled: browse.selectedCount > 0 && !installer.running
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: browse.selected = []
            }
            Item { Layout.fillWidth: true }
            Label {
                objectName: "selectionLabel"
                text: qsTr("%1 selected").arg(browse.selectedCount)
                color: theme.colors.light_foreground || theme.foreground
            }
        }
    }
}
