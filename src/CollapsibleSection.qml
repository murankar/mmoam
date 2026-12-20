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
    // A little breathing room between the header bar and the section body.
    property int bodySpacing: 4
    default property alias content: body.data
    signal toggleRequested()

    Layout.fillWidth: true
    Layout.minimumWidth: 0
    spacing: 6

    // The title's own metrics, so the bar can grow with a large font and the
    // letters can be centred on their cap height instead of on the font's
    // line box (ascent + descent), which leaves the visible text sitting
    // above the middle of the bar.
    FontMetrics {
        id: titleMetrics
        font: titleLabel.font
    }
    readonly property real titleCapHeight: titleMetrics.capitalHeight > 0
        ? titleMetrics.capitalHeight : titleMetrics.xHeight
    // The bar is as tall as the title needs, with room for the descenders.
    readonly property int headerHeight: Math.max(30, titleMetrics.height + 8)

    data: [
        Rectangle {
            id: header
            Layout.fillWidth: true
            Layout.preferredHeight: root.headerHeight
            color: theme.colors.selection || theme.colors.lighter_background || theme.background
            radius: theme.radius

            // The title's baseline is pinned so that its cap height sits in
            // the middle of the bar: the baseline goes half a cap height
            // below the middle, and the letters grow upwards from there.
            Label {
                id: titleLabel
                objectName: "sectionTitle_" + root.sectionId
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.right: arrowLabel.left
                anchors.rightMargin: 8
                anchors.baseline: parent.top
                anchors.baselineOffset: parent.height / 2 + root.titleCapHeight / 2
                text: root.title
                font.bold: true
                color: theme.foreground
                elide: Text.ElideRight
            }
            Label {
                id: arrowLabel
                objectName: "sectionArrow_" + root.sectionId
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.baseline: parent.top
                anchors.baselineOffset: parent.height / 2 + root.titleCapHeight / 2
                text: root.collapsed ? "▸" : "▾"
                color: theme.accent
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
            // The header and the body get a little more room than the
            // layout's own spacing, so the section does not look squashed.
            Layout.topMargin: root.bodySpacing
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
