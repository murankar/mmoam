import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Tamriel Trade Centre: compact updater controls at the top, then price and
// trader-listing search tabs, and the updater's output log at the bottom.
// C++ owns the downloads, the searches, the background service and the log;
// QML only reflects and edits them.
Item {
    id: ttcView
    objectName: "ttcView"
    clip: true

    // The app and the TTC tests provide ttcManager; QML tests that only
    // exercise other views may load the window without it.
    readonly property var ttc: typeof ttcManager !== "undefined" ? ttcManager : null
    readonly property var priceSearchApi: typeof priceSearch !== "undefined" ? priceSearch : null
    readonly property var traderSearchApi: typeof traderSearch !== "undefined" ? traderSearch : null
    readonly property bool typing: intervalSpin.activeFocus || autoOffSpin.activeFocus
                                   || priceSearchField.activeFocus || traderSearchField.activeFocus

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
        spacing: 10
        clip: true
        enabled: false
        opacity: 0.5

        Label {
            Layout.fillWidth: true
            text: qsTr("Lookup")
            font.pixelSize: 26
            font.bold: true
            elide: Text.ElideRight
        }

        // Compact service controls strip.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 8
            clip: true

            RowLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 12
                clip: true

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: 340
                    spacing: 2
                    Label {
                        text: qsTr("Mode")
                        color: theme.colors.muted || theme.foreground
                        font.pixelSize: 12
                    }
                    ComboBox {
                        id: modeCombo
                        objectName: "ttcModeCombo"
                        implicitWidth: 120
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        model: [qsTr("Off"), qsTr("While MMO Addon Manager is open"), qsTr("Persistent")]
                        currentIndex: ttcView.modeIndex(ttcView.ttc ? ttcView.ttc.mode : "off")
                        Material.roundedScale: theme.radius
                        contentItem: Label {
                            text: modeCombo.displayText
                            font: modeCombo.font
                            color: modeCombo.enabled ? theme.foreground
                                                     : (theme.colors.muted || theme.foreground)
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                        }
                        onActivated: function (index) {
                            if (ttcView.ttc)
                                ttcView.ttc.mode = ttcView.modeForIndex(index)
                        }
                    }
                }

                ColumnLayout {
                    Layout.minimumWidth: 0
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
                Layout.minimumWidth: 0
                spacing: 12
                clip: true

                ColumnLayout {
                    Layout.preferredWidth: implicitWidth
                    Layout.minimumWidth: 0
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
                    Layout.preferredWidth: implicitWidth
                    Layout.minimumWidth: 0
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

            }

            Label {
                objectName: "ttcAutoOffHint"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: qsTr("Auto-off stops the background service after this time; 0 means never. Opening MMO Addon Manager resets the timer.")
                color: theme.colors.muted || theme.foreground
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 12
                clip: true
                Label {
                    objectName: "ttcServiceState"
                    text: ttcView.ttc ? ttcView.ttc.serviceState : ""
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
                Label {
                    objectName: "ttcStatusMessage"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: ttcView.ttc ? ttcView.ttc.statusMessage : ""
                    visible: text !== ""
                    wrapMode: Text.Wrap
                    color: theme.accent
                    elide: Text.ElideRight
                }
            }
        }

        TabBar {
            id: ttcTabs
            objectName: "ttcTabs"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            clip: true
            currentIndex: 0
            TabButton {
                text: qsTr("Price search")
                focusPolicy: Qt.NoFocus
            }
            TabButton {
                text: qsTr("Trader listings")
                focusPolicy: Qt.NoFocus
            }
        }

        StackLayout {
            id: ttcPages
            objectName: "ttcPages"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 230
            Layout.minimumHeight: 150
            Layout.minimumWidth: 0
            clip: true
            currentIndex: ttcTabs.currentIndex

            // Price search tab.
            ColumnLayout {
                id: pricesPage
                objectName: "ttcPricesPage"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                spacing: 6
                clip: true

                TextField {
                    id: priceSearchField
                    objectName: "ttcPriceSearch"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    placeholderText: qsTr("Search an item by name")
                    selectByMouse: true
                    Material.roundedScale: theme.radius
                    onAccepted: if (ttcView.priceSearchApi) ttcView.priceSearchApi.search(text)
                    onTextChanged: if (ttcView.priceSearchApi) ttcView.priceSearchApi.search(text)
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 12
                    clip: true
                    Label {
                        objectName: "ttcPriceStatus"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: ttcView.priceSearchApi ? ttcView.priceSearchApi.statusMessage : ""
                        visible: text !== ""
                        wrapMode: Text.Wrap
                        color: theme.colors.muted || theme.foreground
                        font.pixelSize: 12
                    }
                    Label {
                        objectName: "ttcPriceUpdated"
                        text: ttcView.priceSearchApi && ttcView.priceSearchApi.updatedText !== ""
                            ? qsTr("Updated: %1").arg(ttcView.priceSearchApi.updatedText) : ""
                        visible: text !== ""
                        color: theme.colors.muted || theme.foreground
                        font.pixelSize: 12
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 140
                    Layout.minimumHeight: 60
                    Layout.minimumWidth: 0
                    visible: ttcView.priceSearchApi ? ttcView.priceSearchApi.results.length > 0 : false
                    color: theme.colors.lighter_background || theme.background
                    border.color: theme.colors.selection || theme.background
                    radius: Math.min(4, theme.radius)
                    clip: true

                    ListView {
                        id: priceResultsList
                        objectName: "ttcPriceResults"
                        anchors.fill: parent
                        anchors.margins: 4
                        clip: true
                        spacing: 6
                        model: ttcView.priceSearchApi ? ttcView.priceSearchApi.results : []
                        ScrollBar.vertical: ScrollBar {
                            objectName: "ttcPriceResultsScrollBar"
                            policy: ScrollBar.AsNeeded
                        }
                        delegate: Item {
                            id: priceRow
                            objectName: "ttcPriceRow"
                            required property var modelData
                            width: priceResultsList.width
                            height: rowColumn.implicitHeight
                            clip: true
                            ColumnLayout {
                                id: rowColumn
                                anchors.left: parent.left
                                anchors.right: parent.right
                                spacing: 2
                                clip: true
                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 8
                                    clip: true
                                    Label {
                                        objectName: "ttcPriceName"
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        text: priceRow.modelData.name || ""
                                        font.bold: true
                                        elide: Text.ElideRight
                                        color: theme.foreground
                                    }
                                    Label {
                                        objectName: "ttcPriceRegion"
                                        text: priceRow.modelData.region || ""
                                        color: theme.colors.muted || theme.foreground
                                        font.pixelSize: 12
                                    }
                                    Label {
                                        objectName: "ttcPriceSuggested"
                                        Layout.maximumWidth: 180
                                        text: qsTr("Suggested") + ": " + (priceRow.modelData.suggested || "")
                                        color: theme.accent
                                        elide: Text.ElideRight
                                    }
                                }
                                Label {
                                    objectName: "ttcPriceDetails"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("avg %1 · %2–%3 · %4 entries")
                                        .arg(priceRow.modelData.average || "")
                                        .arg(priceRow.modelData.min || "")
                                        .arg(priceRow.modelData.max || "")
                                        .arg(priceRow.modelData.entries || "")
                                    color: theme.colors.muted || theme.foreground
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
            }

            // Trader listings tab.
            ColumnLayout {
                id: tradersPage
                objectName: "ttcTradersPage"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                spacing: 6
                clip: true

                RowLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 8
                    clip: true

                    TextField {
                        id: traderSearchField
                        objectName: "ttcTraderSearch"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        placeholderText: qsTr("Search an item by name")
                        selectByMouse: true
                        Material.roundedScale: theme.radius
                        onAccepted: if (ttcView.traderSearchApi) ttcView.traderSearchApi.search(text)
                        onTextChanged: if (ttcView.traderSearchApi) ttcView.traderSearchApi.search(text)
                    }

                    Button {
                        objectName: "ttcEsoHubButton"
                        text: qsTr("Look up on ESO-Hub")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: Qt.openUrlExternally("https://eso-hub.com/en/vendors")
                    }
                }

                Label {
                    objectName: "ttcTraderSummary"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: ttcView.traderSearchApi ? ttcView.traderSearchApi.listingsSummary : ""
                    visible: text !== ""
                    wrapMode: Text.Wrap
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }

                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: qsTr("Only guild traders you have visited appear here.")
                    wrapMode: Text.Wrap
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }

                Label {
                    objectName: "ttcTraderStatus"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: ttcView.traderSearchApi ? ttcView.traderSearchApi.statusMessage : ""
                    visible: text !== ""
                    wrapMode: Text.Wrap
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 130
                    Layout.minimumHeight: 60
                    Layout.minimumWidth: 0
                    color: theme.colors.lighter_background || theme.background
                    border.color: theme.colors.selection || theme.background
                    radius: Math.min(4, theme.radius)
                    clip: true

                    ListView {
                        id: traderResultsList
                        objectName: "ttcTraderResults"
                        anchors.fill: parent
                        anchors.margins: 4
                        clip: true
                        spacing: 6
                        model: ttcView.traderSearchApi ? ttcView.traderSearchApi.results : []
                        ScrollBar.vertical: ScrollBar {
                            objectName: "ttcTraderResultsScrollBar"
                            policy: ScrollBar.AsNeeded
                        }
                        delegate: Item {
                            id: traderRow
                            objectName: "ttcTraderRow"
                            required property var modelData
                            width: traderResultsList.width
                            height: traderColumn.implicitHeight
                            clip: true
                            ColumnLayout {
                                id: traderColumn
                                anchors.left: parent.left
                                anchors.right: parent.right
                                spacing: 2
                                clip: true
                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 8
                                    clip: true
                                    Label {
                                        objectName: "ttcTraderName"
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        text: traderRow.modelData.item || ""
                                        font.bold: true
                                        elide: Text.ElideRight
                                        color: theme.foreground
                                    }
                                    Label {
                                        objectName: "ttcTraderRegion"
                                        text: traderRow.modelData.region || ""
                                        color: theme.colors.muted || theme.foreground
                                        font.pixelSize: 12
                                    }
                                    Label {
                                        objectName: "ttcTraderPrice"
                                        text: (traderRow.modelData.price || "") + " "
                                              + qsTr("x%1").arg(traderRow.modelData.amount === undefined
                                                                ? "" : traderRow.modelData.amount)
                                        color: theme.accent
                                    }
                                }
                                Label {
                                    objectName: "ttcTraderGuild"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("Guild") + ": " + (traderRow.modelData.guild || "")
                                          + ((traderRow.modelData.npcs || "") !== ""
                                             ? ", " + qsTr("NPC") + ": " + traderRow.modelData.npcs : "")
                                    color: theme.colors.muted || theme.foreground
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                                Label {
                                    objectName: "ttcTraderKiosk"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("Kiosk %1").arg(traderRow.modelData.kioskId || 0)
                                    color: theme.colors.muted || theme.foreground
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 2
            text: qsTr("Output")
            font.bold: true
            color: theme.accent
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 80
            Layout.minimumWidth: 0
            Layout.preferredHeight: 140
            clip: true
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

    // Production UI: the Lookup view is greyed out as "Coming soon", but the
    // backend stays. A running background service can always be stopped.
    Rectangle {
        id: comingSoonCard
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 460)
        height: comingSoonColumn.implicitHeight + 32
        color: theme.background
        border.color: theme.colors.selection || theme.background
        radius: Math.min(8, theme.radius)
        z: 10

        ColumnLayout {
            id: comingSoonColumn
            anchors.fill: parent
            anchors.margins: 16
            spacing: 8

            Label {
                objectName: "ttcComingSoonNotice"
                Layout.fillWidth: true
                text: qsTr("Lookup is coming soon.")
                font.pixelSize: 20
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("The price and trader searches are still being verified.")
                color: theme.colors.muted || theme.foreground
                font.pixelSize: 13
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }
            Loader {
                id: stopServiceLoader
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: active ? 4 : 0
                active: ttcView.ttc !== null && ttcView.ttc.serviceState === "running"
                visible: active
                sourceComponent: Button {
                    objectName: "ttcStopServiceButton"
                    text: qsTr("Stop background service")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: {
                        if (ttcView.ttc)
                            ttcView.ttc.disableService()
                    }
                }
            }
        }
    }
}
