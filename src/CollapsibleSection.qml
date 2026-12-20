import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A titled section with a clickable header. The owning view owns the state:
// it passes `collapsed` and persists changes from `onToggleRequested`.
ColumnLayout {
    id: root

    property string sectionId
    property string title
    property bool collapsed: false
    default property alias content: body.data
    signal toggleRequested()

    Layout.fillWidth: true
    Layout.minimumWidth: 0
    spacing: 6

    data: [
        Rectangle {
            id: header
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            color: theme.colors.selection || theme.colors.lighter_background || theme.background
            radius: theme.radius

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    text: root.title
                    font.bold: true
                    color: theme.foreground
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                }
                Label {
                    Layout.fillHeight: true
                    text: root.collapsed ? "▸" : "▾"
                    color: theme.accent
                    verticalAlignment: Text.AlignVCenter
                }
            }

            MouseArea {
                objectName: "sectionHeader_" + root.sectionId
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.toggleRequested()
            }
        },

        ColumnLayout {
            id: body
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            visible: !root.collapsed
            spacing: 8
        },

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            visible: !root.collapsed
            color: theme.colors.selection || theme.background
            opacity: 0.7
        }
    ]
}
