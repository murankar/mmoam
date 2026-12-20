import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Read-only reference: the shortcut table shares the keyBindings registry with
// Settings, and the paths are the ones the app actually uses.
Item {
    id: helpView
    objectName: "helpView"

    readonly property var scopes: [qsTr("Global"), qsTr("Browse"), qsTr("Installed"), qsTr("Backups")]
    readonly property var pathRows: {
        const rows = [{ label: qsTr("AddOns directory"), value: backend.addonDir }]
        for (const candidate of backend.candidates)
            if (candidate.addonDir !== backend.addonDir)
                rows.push({ label: qsTr("Other server — %1").arg(candidate.label), value: candidate.addonDir })
        rows.push(
            { label: qsTr("Typical Steam path"),
              value: "~/.steam/steam/steamapps/compatdata/306130/pfx/drive_c/users/steamuser/Documents/Elder Scrolls Online/" },
            { label: qsTr("SavedVariables"), value: backend.savedVariablesDir },
            { label: qsTr("Backup directory"), value: backend.backupDir }
        )
        return rows
    }

    function bindingsFor(scope) {
        return keyBindings.bindings.filter(function (binding) { return binding.scope === scope })
    }
    function focusContent() { helpFocus.forceActiveFocus() }

    Item {
        id: helpFocus
        objectName: "helpFocus"
        anchors.fill: parent
    }

    Flickable {
        anchors.fill: parent
        anchors.margins: 24
        clip: true
        contentWidth: width
        contentHeight: helpContent.implicitHeight + 24

        ColumnLayout {
            id: helpContent
            width: parent.width
            spacing: 16

            Label {
                Layout.fillWidth: true
                text: qsTr("Help")
                font.pixelSize: 28
                font.bold: true
                elide: Text.ElideRight
            }

            // a) Keyboard shortcuts, grouped by scope and always in sync.
            CollapsibleSection {
                id: shortcutsSection
                sectionId: "help.shortcuts"
                title: qsTr("Keyboard shortcuts")
                collapsed: backend.collapsedSections[sectionId] === true
                onToggleRequested: backend.toggleSection(sectionId)
                Layout.fillWidth: true
                Layout.minimumWidth: 0

            Repeater {
                model: helpView.scopes
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 4

                    Label {
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        text: modelData
                        font.bold: true
                        color: theme.foreground
                    }
                    Repeater {
                        model: helpView.bindingsFor(modelData)
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 12
                            Label {
                                objectName: "shortcutKey"
                                Layout.preferredWidth: 110
                                text: modelData.sequence
                                color: theme.accent
                                font.bold: true
                            }
                            Label {
                                Layout.fillWidth: true
                                text: modelData.name
                                elide: Text.ElideRight
                                color: theme.foreground
                            }
                        }
                    }
                }
            }
            }

            // b) Removal rules, stated plainly before anything is deleted.
            CollapsibleSection {
                id: removalSection
                sectionId: "help.removal"
                title: qsTr("How removal works")
                collapsed: backend.collapsedSections[sectionId] === true
                onToggleRequested: backend.toggleSection(sectionId)
                Layout.fillWidth: true
                Layout.minimumWidth: 0

            Label {
                Layout.fillWidth: true
                objectName: "removalInstructions"
                wrapMode: Text.Wrap
                color: theme.foreground
                text: qsTr("An add-on or library that another installed add-on needs cannot be removed. The dialog names the add-ons that depend on it, and nothing is deleted.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.foreground
                text: qsTr("When a removal leaves libraries that nothing else needs, the app offers to remove them too or to keep them. Your choice is applied only after you confirm.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.light_foreground || theme.foreground
                text: qsTr("Every outcome is explained in the status: which folders were backed up and removed, and which libraries were kept.")
            }
            }

            // c) Paths, all selectable and each with a Copy button.
            CollapsibleSection {
                id: pathsSection
                sectionId: "help.paths"
                title: qsTr("Paths")
                collapsed: backend.collapsedSections[sectionId] === true
                onToggleRequested: backend.toggleSection(sectionId)
                Layout.fillWidth: true
                Layout.minimumWidth: 0

            Repeater {
                model: helpView.pathRows
                delegate: ColumnLayout {
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: modelData.label
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        TextField {
                            objectName: "pathField"
                            Layout.fillWidth: true
                            text: modelData.value
                            readOnly: true
                            selectByMouse: true
                            Material.roundedScale: theme.radius
                        }
                        Button {
                            objectName: "copyPathButton"
                            text: qsTr("Copy")
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            onClicked: backend.copyToClipboard(helpView.pathRows[index].value)
                        }
                    }
                }
            }
            }
            Item { Layout.fillHeight: true }
        }
    }
}
