import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One pane for both views. All text comes from addonDetails, whose fields are
// filled lazily; the image is loaded asynchronously and a missing one falls
// back to the app icon instead of an error dialog.
Item {
    id: pane
    objectName: "addonDetailsPane"

    // 0 = Browse (Install action), 1 = Installed (Remove action).
    property int mode: 0
    property bool changelogExpanded: false
    readonly property bool installedMode: pane.mode === 1

    signal removeRequested()

    visible: addonDetails.open

    Rectangle {
        anchors.fill: parent
        color: theme.colors.lighter_background || theme.background
        radius: Math.min(4, theme.radius)
        border.color: theme.colors.selection || theme.background
        border.width: 1
    }

    RowLayout {
        id: detailHeader
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.topMargin: 6
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        spacing: 4

        Item { Layout.fillWidth: true }
        Button {
            id: detailCloseButton
            objectName: "detailCloseButton"
            text: qsTr("Close")
            focusPolicy: Qt.NoFocus
            Material.roundedScale: theme.radius
            onClicked: addonDetails.close()
        }
    }

    Flickable {
        id: flick
        objectName: "detailsFlickable"
        anchors.top: detailHeader.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        anchors.bottomMargin: 6
        clip: true
        contentWidth: width
        contentHeight: Math.max(content.implicitHeight + 8, flick.height)
        ScrollBar.vertical: ScrollBar {
            objectName: "detailsScrollBar"
            policy: ScrollBar.AsNeeded
        }

        ColumnLayout {
            id: content
            width: flick.width
            spacing: 4

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 120
                color: theme.colors.selection || theme.background
                radius: Math.min(4, theme.radius)
                clip: true

                Image {
                    id: image
                    objectName: "detailImage"
                    anchors.fill: parent
                    anchors.margins: 6
                    asynchronous: true
                    cache: true
                    fillMode: Image.PreserveAspectFit
                    source: addonDetails.detailImageUrl
                    visible: status === Image.Ready
                }

                Item {
                    objectName: "detailPlaceholder"
                    anchors.fill: parent
                    visible: image.status !== Image.Ready
                    Image {
                        anchors.centerIn: parent
                        width: 56
                        height: 56
                        source: "qrc:/mmoam.svg"
                        asynchronous: true
                        fillMode: Image.PreserveAspectFit
                        opacity: 0.55
                    }
                    Label {
                        objectName: "detailImageHint"
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 4
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("No image available")
                        color: theme.colors.light_foreground || theme.foreground
                        font.pixelSize: 12
                    }
                }
            }

            Label {
                objectName: "detailTitle"
                Layout.fillWidth: true
                text: addonDetails.detailName
                font.bold: true
                font.pixelSize: 18
                wrapMode: Text.Wrap
                color: theme.foreground
            }

            Label {
                objectName: "detailAuthor"
                Layout.fillWidth: true
                text: addonDetails.detailAuthor
                wrapMode: Text.Wrap
                color: theme.accent
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 2
                rowSpacing: 2
                columnSpacing: 8

                Label {
                    Layout.preferredWidth: 62
                    Layout.maximumWidth: 62
                    Layout.fillWidth: false
                    text: qsTr("Version")
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
                Label {
                    objectName: "detailVersion"
                    Layout.fillWidth: true
                    text: addonDetails.detailVersion
                    elide: Text.ElideRight
                    color: theme.foreground
                    font.pixelSize: 12
                }
                Label {
                    Layout.preferredWidth: 62
                    Layout.maximumWidth: 62
                    Layout.fillWidth: false
                    text: qsTr("Updated")
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
                Label {
                    objectName: "detailDate"
                    Layout.fillWidth: true
                    text: addonDetails.detailDate
                    elide: Text.ElideRight
                    color: theme.foreground
                    font.pixelSize: 12
                }
                Label {
                    Layout.preferredWidth: 62
                    Layout.maximumWidth: 62
                    Layout.fillWidth: false
                    text: qsTr("Downloads")
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                    visible: addonDetails.detailDownloads !== ""
                }
                Label {
                    objectName: "detailDownloads"
                    Layout.fillWidth: true
                    text: translator.language
                          ? Number(addonDetails.detailDownloads).toLocaleString(Qt.locale(), "f", 0)
                          : addonDetails.detailDownloads
                    visible: addonDetails.detailDownloads !== ""
                    elide: Text.ElideRight
                    color: theme.foreground
                    font.pixelSize: 12
                }
                Label {
                    Layout.preferredWidth: 62
                    Layout.maximumWidth: 62
                    Layout.fillWidth: false
                    text: qsTr("Category")
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                    visible: addonDetails.detailCategory !== ""
                }
                Label {
                    objectName: "detailCategory"
                    Layout.fillWidth: true
                    text: addonDetails.detailCategory
                    visible: addonDetails.detailCategory !== ""
                    elide: Text.ElideRight
                    color: theme.foreground
                    font.pixelSize: 12
                }
            }

            Label {
                objectName: "detailLoading"
                Layout.fillWidth: true
                visible: addonDetails.detailLoading
                text: qsTr("Loading details…")
                color: theme.accent
                wrapMode: Text.Wrap
            }
            Label {
                objectName: "detailError"
                Layout.fillWidth: true
                visible: addonDetails.detailError !== ""
                text: addonDetails.detailError
                color: theme.colors.red || theme.foreground
                wrapMode: Text.Wrap
                font.pixelSize: 12
            }

            TextEdit {
                id: descriptionLabel
                objectName: "detailDescription"
                Layout.fillWidth: true
                readOnly: true
                selectByMouse: true
                padding: 0
                text: addonDetails.detailDescription
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                color: theme.foreground
                font.pixelSize: 12
            }

            Button {
                id: changelogToggle
                objectName: "changelogToggle"
                Layout.fillWidth: true
                text: pane.changelogExpanded ? qsTr("Hide changelog") : qsTr("Show changelog")
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: pane.changelogExpanded = !pane.changelogExpanded
            }

            TextEdit {
                objectName: "detailChangelog"
                Layout.fillWidth: true
                readOnly: true
                selectByMouse: true
                padding: 0
                visible: pane.changelogExpanded && addonDetails.detailChangelog !== ""
                text: addonDetails.detailChangelog
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                color: theme.colors.light_foreground || theme.foreground
                font.pixelSize: 12
            }

            Flow {
                Layout.fillWidth: true
                spacing: 6

                Button {
                    id: installDetailButton
                    objectName: "detailInstallButton"
                    visible: !pane.installedMode
                    enabled: addonDetails.detailUid !== "" && !addonDetails.detailInstalled
                             && backend.setupComplete && !installer.running
                    text: addonDetails.detailInstalled ? qsTr("Installed") : qsTr("Install")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: installer.install([addonDetails.detailUid])
                    contentItem: Label {
                        text: installDetailButton.text
                        font: installDetailButton.font
                        color: installDetailButton.enabled ? theme.accent : theme.colors.muted || theme.foreground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                Button {
                    objectName: "detailRemoveButton"
                    visible: pane.installedMode
                    enabled: !installer.running
                    text: qsTr("Remove")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: pane.removeRequested()
                }

                Button {
                    id: websiteButton
                    objectName: "detailWebsiteButton"
                    visible: addonDetails.detailInfoUrl !== ""
                    text: qsTr("View on ESOUI")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: backend.openUrl(addonDetails.detailInfoUrl)
                    contentItem: Label {
                        text: websiteButton.text
                        font: websiteButton.font
                        color: theme.accent
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

            }
            Item { Layout.fillHeight: true }
        }
    }

    function expandChangelog() { pane.changelogExpanded = true }
    function scrollToDescription() {
        flick.contentY = Math.max(0, descriptionLabel.y - 10)
    }
    function scrollToChangelog() {
        flick.contentY = Math.max(0, changelogToggle.y + changelogToggle.height - flick.height + 40)
    }
}
