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

    // The window's font is bound to the backend's resolved font, so a saved
    // font size takes effect at once. Setting QGuiApplication's font alone
    // would not: the controls resolve their inherited font only once, when
    // they are created, and never look at the app font again.
    font: backend.appFont

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool dependencyDialogOpen: dependencyDialog.opened
    readonly property var sectionModel: [
        { name: qsTr("Browse"), index: 0 },
        { name: qsTr("Installed"), index: 1 },
        { name: qsTr("Backups"), index: 2 },
        { name: qsTr("Help"), index: 3 },
        { name: qsTr("Settings"), index: 4 },
        { name: qsTr("About"), index: 5 },
        { name: qsTr("Lookup"), index: 6 }
    ]
    // Font family choices: Default first, then the installed families sorted.
    readonly property var fontFamilyModel: {
        const families = Qt.fontFamilies()
        families.sort()
        return [qsTr("Default")].concat(families)
    }
    function fontFamilyIndex(family) {
        if (family === "") return 0
        const index = fontFamilyModel.indexOf(family)
        return index >= 0 ? index : 0
    }
    // Every editable Omarchy theme key, grouped for the custom theme editor.
    readonly property var themeGroups: [
        { title: qsTr("Core"), keys: ["accent", "selection", "muted", "background",
                                      "dark_background", "darker_background", "lighter_background"] },
        { title: qsTr("Text"), keys: ["foreground", "dark_foreground", "light_foreground", "bright_foreground"] },
        { title: qsTr("Semantic"), keys: ["red", "yellow", "orange", "green", "cyan", "blue", "magenta", "brown"] },
        { title: qsTr("Bright"), keys: ["bright_red", "bright_yellow", "bright_green", "bright_cyan",
                                        "bright_blue", "bright_magenta"] },
        { title: qsTr("Borders & misc"), keys: ["active_border_color", "active_tab_background",
                                                "hyprland_active_border", "hyprland_inactive_border",
                                                "icon_mark", "splash_accent", "splash_foreground"] }
    ]
    // Dialogs swallow keys themselves; search fields only quiet single-key
    // shortcuts. Escape still works while a search field has the keyboard.
    readonly property bool dialogOpen: dependencyDialog.opened || firstRun.opened || aboutDialog.opened
                                       || ptsCopyDialog.opened || ptsSwitchDialog.opened
                                       || help.opened || (win.section === 1 && installedPage.dialogOpen)
                                       || (win.section === 2 && backupsPage.dialogOpen)
    readonly property bool typing: addonField.activeFocus || backupField.activeFocus || win.dialogOpen
                                   || (win.section === 0 && browsePage.searchActive)
                                   || (win.section === 1 && installedPage.searchActive)
                                   || (win.section === 6 && ttc.typing)
                                   || win.capturingKey
    property int section: 0
    property int sidebarIndex: 0
    property bool capturingKey: false
    property bool firstRunDismissed: false

    function save() {
        backend.saveSettings(addonField.text, backupField.text,
                             serverDirForIndex(serverCombo.currentIndex))
    }
    // The server combo and save() share one index <-> value mapping so a PTS
    // index can never be written as "live" by accident.
    function serverIndexFor(dir) {
        if (dir === "pts") return 2
        if (dir === "liveeu") return 1
        return 0
    }
    function serverDirForIndex(index) {
        if (index === 2) return "pts"
        if (index === 1) return "liveeu"
        return "live"
    }

    function focusSidebar() { sidebarFocus.forceActiveFocus() }
    function openSection(index) {
        win.section = index
        if (index === 5) aboutDialog.open()
    }
    function focusContent() {
        switch (win.section) {
        case 0: browsePage.focusContent(); break
        case 1: installedPage.focusContent(); break
        case 2: backupsPage.focusContent(); break
        case 3: helpPage.focusContent(); break
        case 4: addonField.forceActiveFocus(); break
        case 6: ttcPage.focusContent(); break
        default: aboutFocus.forceActiveFocus(); break
        }
    }

    Component.onCompleted: {
        if (!backend.setupComplete) firstRun.open()
        win.focusSidebar()
    }
    onSectionChanged: {
        win.sidebarIndex = win.section
        addonDetails.close()
        if (win.section === 2) backupsPage.refresh()
    }
    Connections {
        target: backend
        function onSetupCompleteChanged() {
            if (backend.setupComplete && firstRun.opened)
                firstRun.close()
        }
    }
    // The backend asks once when PTS is enabled and again after a copy; the
    // answers live in the dialogs below.
    Connections {
        target: backend
        function onPtsCopyRequested() { ptsCopyDialog.open() }
        function onPtsSwitchRequested() { ptsSwitchDialog.open() }
        // Re-sync the combo when the folder changes from anywhere (PTS
        // switch, toggle fallback), since a user pick breaks its binding.
        function onServerDirChanged() { serverCombo.currentIndex = win.serverIndexFor(backend.serverDir) }
        function onPtsEnabledChanged() { ptsEnabledSwitch.checked = backend.ptsEnabled }
        // Keep the font controls in step after a reset or an external change.
        // The size spin keeps its own binding, so it follows the backend.
        function onFontFamilyChanged() { fontFamilyCombo.currentIndex = win.fontFamilyIndex(backend.fontFamily) }
        function onFontUnitChanged() { fontUnitCombo.currentIndex = backend.fontUnit === "px" ? 1 : 0 }
    }

    // Every key is read from the registry, so rebinding takes effect at once.
    Shortcut { sequence: keyBindings.sequences["quit"]; enabled: !win.typing; onActivated: Qt.quit() }
    Shortcut { sequence: keyBindings.sequences["shortcuts"]; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: keyBindings.sequences["settings"]; enabled: !win.typing; onActivated: win.openSection(4) }
    Shortcut { sequence: keyBindings.sequences["about"]; enabled: !win.typing; onActivated: aboutDialog.open() }
    Shortcut { sequence: keyBindings.sequences["backToSidebar"]; enabled: (!win.dialogOpen || win.dependencyDialogOpen) && !win.capturingKey
        onActivated: {
            if (dependencyDialog.opened) installer.cancelConfirmation()
            else if (firstRun.opened) firstRun.close()
            else if (ptsCopyDialog.opened) ptsCopyDialog.close()
            else if (ptsSwitchDialog.opened) ptsSwitchDialog.close()
            else if (aboutDialog.opened) aboutDialog.close()
            else if (help.opened) help.close()
            else if (addonDetails.open) {
                // Closing details keeps the list's keyboard focus.
                addonDetails.close()
                if (win.section === 0) browsePage.focusList()
                else if (win.section === 1) installedPage.focusList()
            } else win.focusSidebar()
        }
    }
    Shortcut { sequence: keyBindings.sequences["focusContent"]; enabled: !win.typing && !win.dialogOpen; onActivated: win.focusContent() }
    Shortcut {
        sequence: keyBindings.sequences["toggleDetails"]
        enabled: !win.typing && !win.dialogOpen && (win.section === 0 || win.section === 1)
        onActivated: {
            if (addonDetails.open) {
                addonDetails.close()
                if (win.section === 0) browsePage.focusList()
                else installedPage.focusList()
            } else if (win.section === 0) browsePage.openCurrentDetails()
            else installedPage.openCurrentDetails()
        }
    }
    // Number shortcuts still work but are no longer shown on the sidebar or
    // advertised in the shortcut table; arrows and Enter are the way in.
    Shortcut { sequence: keyBindings.sequences["goBrowse"]; enabled: !win.typing; onActivated: win.openSection(0) }
    Shortcut { sequence: keyBindings.sequences["goInstalled"]; enabled: !win.typing; onActivated: win.openSection(1) }
    Shortcut { sequence: keyBindings.sequences["goBackups"]; enabled: !win.typing; onActivated: win.openSection(2) }
    Shortcut { sequence: keyBindings.sequences["goSettings"]; enabled: !win.typing; onActivated: win.openSection(4) }
    Shortcut { sequence: keyBindings.sequences["goAbout"]; enabled: !win.typing; onActivated: win.openSection(5) }
    Shortcut { sequence: keyBindings.sequences["goHelp"]; enabled: !win.typing; onActivated: win.openSection(3) }
    Shortcut { sequence: keyBindings.sequences["goTtc"]; enabled: !win.typing; onActivated: win.openSection(6) }

    Shortcut { sequence: keyBindings.sequences["backUpNow"]; enabled: win.section === 2 && !win.typing && !backupManager.busy; onActivated: backupsPage.backUpNow() }
    Shortcut { sequence: keyBindings.sequences["toggleSelection"]; enabled: win.section === 0 && !win.typing; onActivated: browsePage.toggleCurrent() }
    Shortcut { sequence: keyBindings.sequences["toggleUpdates"]; enabled: win.section === 1 && !win.typing; onActivated: installedPage.toggleUpdatesOnly() }
    Shortcut { sequence: keyBindings.sequences["installSelected"]; enabled: win.dependencyDialogOpen || (!win.typing && win.section === 0)
        onActivated: {
            if (win.dependencyDialogOpen) installer.confirmWithDependencies()
            else if (browsePage.selectedCount > 0) browsePage.installSelected()
        }
    }
    Shortcut { sequence: keyBindings.sequences["updateAll"]; enabled: !win.dependencyDialogOpen && win.section === 1 && !win.typing
        onActivated: installedPage.updateAll()
    }
    Shortcut { sequence: keyBindings.sequences["refreshBrowse"]; enabled: !win.dependencyDialogOpen && win.section === 0; onActivated: browsePage.refresh() }
    Shortcut { sequence: keyBindings.sequences["refreshInstalled"]; enabled: !win.dependencyDialogOpen && win.section === 1; onActivated: installedPage.refresh() }
    Shortcut { sequence: keyBindings.sequences["updateSelected"]; enabled: win.section === 1 && !win.typing && !installer.running; onActivated: installedPage.updateCurrent() }
    Shortcut { sequence: keyBindings.sequences["removeSelected"]; enabled: win.section === 1 && !win.typing && !installer.running; onActivated: installedPage.confirmRemoval() }
    Shortcut { sequence: keyBindings.sequences["refreshBackups"]; enabled: win.section === 2 && !win.typing && !backupManager.busy; onActivated: backupsPage.refresh() }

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

                // The sidebar owns the keyboard on launch; arrows move the
                // selection and Enter opens it, keeping focus here.
                Item {
                    id: sidebarFocus
                    objectName: "sidebarFocus"
                    anchors.fill: parent
                    focus: true
                    Keys.onUpPressed: win.sidebarIndex = Math.max(0, win.sidebarIndex - 1)
                    Keys.onDownPressed: win.sidebarIndex = Math.min(win.sectionModel.length - 1, win.sidebarIndex + 1)
                    Keys.onReturnPressed: win.openSection(win.sidebarIndex)
                    Keys.onEnterPressed: win.openSection(win.sidebarIndex)
                }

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
                        model: win.sectionModel
                        delegate: Button {
                            id: sectionButton
                            required property var modelData
                            readonly property bool comingSoon: modelData.index === 6
                            Layout.fillWidth: true
                            flat: true
                            checked: win.sidebarIndex === modelData.index
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            onClicked: {
                                win.sidebarIndex = modelData.index
                                win.openSection(modelData.index)
                            }
                            contentItem: ColumnLayout {
                                spacing: 0
                                Label {
                                    Layout.fillWidth: true
                                    text: sectionButton.modelData.name
                                    color: sectionButton.comingSoon
                                           ? (theme.colors.muted || theme.foreground)
                                           : (sectionButton.checked ? theme.accent : theme.foreground)
                                    elide: Text.ElideRight
                                    verticalAlignment: Text.AlignVCenter
                                }
                                Label {
                                    objectName: sectionButton.comingSoon ? "ttcComingSoonSidebarHint" : ""
                                    Layout.fillWidth: true
                                    visible: sectionButton.comingSoon
                                    text: qsTr("Coming soon")
                                    color: theme.colors.muted || theme.foreground
                                    font.pixelSize: 11
                                    elide: Text.ElideRight
                                }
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
                        function focusContent() { browse.focusSearch() }
                        function releaseFocus() { browse.releaseFocus() }
                        function openCurrentDetails() { browse.openCurrentDetails() }
                        function closeDetails() { browse.closeDetails() }
                        function focusList() { browse.focusList() }

                        BrowseView {
                            id: browse
                            anchors.fill: parent
                            onOpenSettingsRequested: win.openSection(4)
                        }
                    }

                    // Installed: what lives in AddOns, its updates and removal.
                    Item {
                        id: installedPage
                        property alias searchActive: installed.searchActive
                        property alias dialogOpen: installed.dialogOpen
                        function focusSearch() { installed.focusSearch() }
                        function focusContent() { installed.focusSearch() }
                        function releaseFocus() { installed.releaseFocus() }
                        function refresh() { installed.refresh() }
                        function updateCurrent() { installed.updateCurrent() }
                        function updateAll() { installed.updateAll() }
                        function toggleUpdatesOnly() { installed.toggleUpdatesOnly() }
                        function confirmRemoval() { installed.confirmRemoval() }
                        function openCurrentDetails() { installed.openCurrentDetails() }
                        function closeDetails() { installed.closeDetails() }
                        function focusList() { installed.focusList() }

                        InstalledView {
                            id: installed
                            anchors.fill: parent
                            onOpenSettingsRequested: win.openSection(4)
                        }
                    }

                    // Backups: SavedVariables snapshots and add-on backups.
                    Item {
                        id: backupsPage
                        property alias dialogOpen: backups.dialogOpen
                        function refresh() { backups.refresh() }
                        function backUpNow() { backups.backUpNow() }
                        function focusContent() { backups.focusContent() }

                        BackupsView {
                            id: backups
                            anchors.fill: parent
                            onOpenSettingsRequested: win.openSection(4)
                        }
                    }

                    // Help: shortcuts, how removal works and the paths in use.
                    Item {
                        id: helpPage
                        function focusContent() { helpView.focusContent() }
                        HelpView {
                            id: helpView
                            anchors.fill: parent
                        }
                    }

                    // Settings: paths, detected ESO folders, server, bindings.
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

                                // Appearance: optional user palette over the
                                // Omarchy theme, saved and applied live.
                                CollapsibleSection {
                                    id: appearanceSection
                                    objectName: "appearanceSection"
                                    sectionId: "settings.appearance"
                                    title: qsTr("Appearance")
                                    collapsed: backend.collapsedSections[sectionId] === true
                                    onToggleRequested: backend.toggleSection(sectionId)
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    Layout.topMargin: 4

                                    Switch {
                                        id: customThemeSwitch
                                        objectName: "customThemeSwitch"
                                        text: qsTr("Use custom theme")
                                        checked: backend.customThemeEnabled
                                        onCheckedChanged: backend.customThemeEnabled = checked
                                    }
                                    Button {
                                        id: customThemeResetButton
                                        objectName: "customThemeResetButton"
                                        visible: backend.customThemeEnabled
                                        text: qsTr("Reset to system default")
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.resetCustomTheme()
                                    }
                                }

                                CollapsibleSection {
                                    id: themeSection
                                    sectionId: "settings.theme"
                                    title: qsTr("Theme")
                                    collapsed: backend.collapsedSections[sectionId] === true
                                    onToggleRequested: backend.toggleSection(sectionId)
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0

                                    // Compact inner scroller keeps all keys
                                    // within the window; rows elide and clip
                                    // like TtcView.
                                    Flickable {
                                        objectName: "customThemeEditor"
                                        visible: backend.customThemeEnabled && !themeSection.collapsed
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        Layout.preferredHeight: visible ? 230 : 0
                                        clip: true
                                        contentWidth: width
                                        contentHeight: customThemeGroupsColumn.implicitHeight

                                        ColumnLayout {
                                            id: customThemeGroupsColumn
                                            width: parent.width
                                            spacing: 8

                                            Repeater {
                                                model: win.themeGroups
                                                delegate: ColumnLayout {
                                                    id: themeGroup
                                                    required property var modelData
                                                    Layout.fillWidth: true
                                                    Layout.minimumWidth: 0
                                                    spacing: 4
                                                    clip: true

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: themeGroup.modelData.title
                                                        font.bold: true
                                                        elide: Text.ElideRight
                                                    }
                                                    Repeater {
                                                        model: themeGroup.modelData.keys
                                                        delegate: RowLayout {
                                                            id: themeKeyRow
                                                            required property string modelData
                                                            Layout.fillWidth: true
                                                            Layout.minimumWidth: 0
                                                            spacing: 8
                                                            clip: true

                                                            Label {
                                                                Layout.fillWidth: true
                                                                Layout.minimumWidth: 0
                                                                text: themeKeyRow.modelData
                                                                elide: Text.ElideRight
                                                                color: theme.colors.muted || theme.foreground
                                                                font.pixelSize: 12
                                                            }
                                                            Rectangle {
                                                                objectName: "customThemeSwatch_" + themeKeyRow.modelData
                                                                implicitWidth: 20
                                                                implicitHeight: 20
                                                                color: backend.customTheme[themeKeyRow.modelData] !== undefined
                                                                       ? backend.customTheme[themeKeyRow.modelData]
                                                                       : (theme.colors[themeKeyRow.modelData] || theme.background)
                                                                border.width: 1
                                                                border.color: theme.colors.muted || theme.foreground
                                                            }
                                                            TextField {
                                                                id: customThemeField
                                                                objectName: "customThemeValue_" + themeKeyRow.modelData
                                                                Layout.preferredWidth: 110
                                                                Layout.minimumWidth: 90
                                                                selectByMouse: true
                                                                Material.roundedScale: theme.radius
                                                                text: backend.customTheme[themeKeyRow.modelData] !== undefined
                                                                      ? backend.customTheme[themeKeyRow.modelData]
                                                                      : (theme.colors[themeKeyRow.modelData] !== undefined
                                                                         ? String(theme.colors[themeKeyRow.modelData]) : "")
                                                                onTextChanged: {
                                                                    const key = themeKeyRow.modelData
                                                                    const typed = text.toLowerCase()
                                                                    if (!/^#[0-9a-fA-F]{6}$/.test(typed))
                                                                        return
                                                                    const current = backend.customTheme[key]
                                                                    if (current !== undefined && current.toString().toLowerCase() === typed)
                                                                        return
                                                                    const baseValue = theme.colors[key] !== undefined
                                                                                    ? String(theme.colors[key]).toLowerCase() : ""
                                                                    if (current === undefined && baseValue === typed)
                                                                        return
                                                                    backend.setCustomThemeColor(key, typed)
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }

                                // App-wide font override: family, size
                                // and unit, saved and applied live.
                                CollapsibleSection {
                                    id: fontSection
                                    sectionId: "settings.font"
                                    title: qsTr("Font")
                                    collapsed: backend.collapsedSections[sectionId] === true
                                    onToggleRequested: backend.toggleSection(sectionId)
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        spacing: 8
                                        clip: true

                                        ComboBox {
                                            id: fontFamilyCombo
                                            objectName: "fontFamilyCombo"
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            Layout.preferredWidth: 280
                                            model: win.fontFamilyModel
                                            currentIndex: win.fontFamilyIndex(backend.fontFamily)
                                            Material.roundedScale: theme.radius
                                            onActivated: function (index) {
                                                backend.fontFamily = index > 0 ? String(win.fontFamilyModel[index]) : ""
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.minimumWidth: 0
                                            spacing: 2
                                            Label {
                                                text: qsTr("Font size")
                                                color: theme.colors.muted || theme.foreground
                                                font.pixelSize: 12
                                            }
                                            SpinBox {
                                                id: fontSizeSpin
                                                objectName: "fontSizeSpin"
                                                Layout.preferredWidth: 128
                                                Layout.minimumWidth: 110
                                                // The spinner always shows a size, never a word: it
                                                // starts on the system font size and only an
                                                // explicit choice becomes an override.
                                                from: 6
                                                to: 72
                                                editable: true
                                                textFromValue: function (value) {
                                                    return String(value)
                                                }
                                                valueFromText: function (text) {
                                                    const parsed = parseInt(text, 10)
                                                    if (isNaN(parsed)) return fontSizeSpin.value
                                                    return Math.max(6, Math.min(72, parsed))
                                                }
                                                value: backend.fontSize > 0 ? backend.fontSize : backend.defaultFontSize
                                                Material.roundedScale: theme.radius
                                                onValueModified: {
                                                    // The spin never goes below 6, so the value is
                                                    // always a valid override.
                                                    backend.fontSize = value
                                                }
                                            }
                                        }
                                        ColumnLayout {
                                            Layout.minimumWidth: 0
                                            spacing: 2
                                            Label {
                                                text: qsTr("Unit")
                                                color: theme.colors.muted || theme.foreground
                                                font.pixelSize: 12
                                            }
                                            ComboBox {
                                                id: fontUnitCombo
                                                objectName: "fontUnitCombo"
                                                Layout.preferredWidth: 76
                                                Layout.minimumWidth: 64
                                                model: [qsTr("pt"), qsTr("px")]
                                                currentIndex: backend.fontUnit === "px" ? 1 : 0
                                                Material.roundedScale: theme.radius
                                                onActivated: function (index) {
                                                    backend.fontUnit = index === 1 ? "px" : "pt"
                                                }
                                            }
                                        }
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8
                                        Button {
                                            id: fontResetButton
                                            objectName: "fontResetButton"
                                            text: qsTr("Reset font")
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: theme.radius
                                            onClicked: backend.resetFont()
                                        }
                                        Item { Layout.fillWidth: true }
                                    }
                                }

                                CollapsibleSection {
                                    id: foldersSection
                                    sectionId: "settings.folders"
                                    title: qsTr("Folders")
                                    collapsed: backend.collapsedSections[sectionId] === true
                                    onToggleRequested: backend.toggleSection(sectionId)
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0

                                TextField {
                                    id: addonField
                                    objectName: "addonField"
                                    Layout.fillWidth: true
                                    Layout.topMargin: 5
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
                                    delegate: ColumnLayout {
                                        id: candidateRow
                                        required property var modelData
                                        required property int index
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        spacing: 2
                                        Button {
                                            id: candidateButton
                                            Layout.fillWidth: true
                                            flat: true
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: theme.radius
                                            onClicked: backend.applyCandidate(candidateRow.index)
                                            contentItem: Label {
                                                text: candidateRow.modelData.label + " — " + candidateRow.modelData.addonDir
                                                elide: Text.ElideMiddle
                                                verticalAlignment: Text.AlignVCenter
                                                color: theme.foreground
                                            }
                                        }
                                        Rectangle {
                                            objectName: "rowDivider"
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 1
                                            color: theme.colors.selection || theme.background
                                            opacity: 0.7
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
                                    Layout.topMargin: 4
                                    text: qsTr("Server folder")
                                    font.bold: true
                                }
                                ComboBox {
                                    id: serverCombo
                                    objectName: "serverCombo"
                                    Layout.fillWidth: true
                                    model: backend.ptsEnabled
                                           ? [qsTr("Live NA"), qsTr("Live EU"), qsTr("PTS")]
                                           : [qsTr("Live NA"), qsTr("Live EU")]
                                    currentIndex: win.serverIndexFor(backend.serverDir)
                                    onActivated: backend.serverDir = win.serverDirForIndex(index)
                                    Material.roundedScale: theme.radius
                                }
                                }

                                // PTS is opt-in: enabling it offers a one-time
                                // copy into the sibling pts folder.
                                CollapsibleSection {
                                    id: ptsSection
                                    sectionId: "settings.pts"
                                    title: qsTr("PTS")
                                    collapsed: backend.collapsedSections[sectionId] === true
                                    onToggleRequested: backend.toggleSection(sectionId)
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0

                                    Switch {
                                        id: ptsEnabledSwitch
                                        objectName: "ptsEnabledSwitch"
                                        text: qsTr("Enable PTS")
                                        checked: backend.ptsEnabled
                                        // checkedChanged also covers Switch.toggle()
                                        // (which does not emit toggled()).
                                        onCheckedChanged: backend.ptsEnabled = checked
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        text: qsTr("Manage add-ons in the Public Test Server folder as well as live.")
                                        color: theme.colors.muted || theme.foreground
                                        font.pixelSize: 12
                                    }
                                    Button {
                                        objectName: "ptsResetChoiceButton"
                                        visible: backend.ptsCopyDefault !== "" || backend.ptsSwitchDefault !== ""
                                        text: qsTr("Reset PTS choice")
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.resetPtsChoice()
                                    }
                                }

                                // Key bindings: one row per action, with live
                                // capture, conflict feedback and reset.
                                CollapsibleSection {
                                    id: keyBindingsCollapsible
                                    sectionId: "settings.keybindings"
                                    title: qsTr("Key bindings")
                                    collapsed: backend.collapsedSections[sectionId] === true
                                    onToggleRequested: backend.toggleSection(sectionId)
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0

                                ColumnLayout {
                                    id: keyBindingsSection
                                    objectName: "keyBindingsSection"
                                    Layout.fillWidth: true
                                    Layout.topMargin: 8
                                    spacing: 8

                                    property string captureId: ""
                                    property string captureRequest: ""
                                    property string message: ""
                                    property bool conflictPreviewRequest: false

                                    onConflictPreviewRequestChanged: {
                                        if (conflictPreviewRequest) {
                                            message = "Ctrl+Q is already used by Quit."
                                            conflictPreviewRequest = false
                                        }
                                    }
                                    onCaptureRequestChanged: {
                                        if (captureRequest !== "") {
                                            startCapture(captureRequest)
                                            captureRequest = ""
                                        }
                                    }

                                    function startCapture(id) {
                                        keyBindingsSection.captureId = id
                                        keyBindingsSection.message = ""
                                        win.capturingKey = true
                                        captureFocus.forceActiveFocus()
                                    }
                                    function startCapturePreview() {
                                        const id = keyBindings.bindings.length > 0 ? keyBindings.bindings[0].id : ""
                                        if (id !== "") startCapture(id)
                                    }
                                    function keyName(key) {
                                        if (key >= Qt.Key_A && key <= Qt.Key_Z) return String.fromCharCode(key)
                                        if (key >= Qt.Key_0 && key <= Qt.Key_9) return String.fromCharCode(key)
                                        switch (key) {
                                        case Qt.Key_Escape: return "Escape"
                                        case Qt.Key_Return: return "Return"
                                        case Qt.Key_Enter: return "Enter"
                                        case Qt.Key_Space: return "Space"
                                        case Qt.Key_Tab: return "Tab"
                                        case Qt.Key_Backspace: return "Backspace"
                                        case Qt.Key_Delete: return "Delete"
                                        case Qt.Key_Insert: return "Insert"
                                        case Qt.Key_Home: return "Home"
                                        case Qt.Key_End: return "End"
                                        case Qt.Key_PageUp: return "PageUp"
                                        case Qt.Key_PageDown: return "PageDown"
                                        case Qt.Key_Left: return "Left"
                                        case Qt.Key_Right: return "Right"
                                        case Qt.Key_Up: return "Up"
                                        case Qt.Key_Down: return "Down"
                                        case Qt.Key_Question: return "?"
                                        case Qt.Key_Slash: return "/"
                                        case Qt.Key_Comma: return ","
                                        case Qt.Key_Period: return "."
                                        case Qt.Key_Colon: return ":"
                                        case Qt.Key_Semicolon: return ";"
                                        case Qt.Key_BracketLeft: return "["
                                        case Qt.Key_BracketRight: return "]"
                                        default: return ""
                                        }
                                    }
                                    function combo(event) {
                                        let parts = []
                                        if (event.modifiers & Qt.ControlModifier) parts.push("Ctrl")
                                        if (event.modifiers & Qt.AltModifier) parts.push("Alt")
                                        if (event.modifiers & Qt.ShiftModifier) parts.push("Shift")
                                        if (event.modifiers & Qt.MetaModifier) parts.push("Meta")
                                        const name = keyBindingsSection.keyName(event.key)
                                        if (name === "") return ""
                                        parts.push(name)
                                        return parts.join("+")
                                    }

                                    Item {
                                        id: captureFocus
                                        objectName: "captureFocus"
                                        Layout.preferredHeight: keyBindingsSection.captureId !== "" ? 28 : 0
                                        focus: false
                                        Keys.onPressed: function(event) {
                                            if (keyBindingsSection.captureId === "")
                                                return
                                            event.accepted = true
                                            if (event.key === Qt.Key_Escape) {
                                                keyBindingsSection.captureId = ""
                                                keyBindingsSection.message = qsTr("Rebinding cancelled.")
                                                win.capturingKey = false
                                                win.focusSidebar()
                                                return
                                            }
                                            const combo = keyBindingsSection.combo(event)
                                            if (combo === "")
                                                return
                                            const result = keyBindings.setBinding(keyBindingsSection.captureId, combo)
                                            keyBindingsSection.message = result.message
                                            if (result.ok) {
                                                keyBindingsSection.captureId = ""
                                                win.capturingKey = false
                                                win.focusSidebar()
                                            }
                                        }
                                        RowLayout {
                                            anchors.fill: parent
                                            spacing: 8
                                            visible: keyBindingsSection.captureId !== ""
                                            Label {
                                                text: qsTr("Press a key combination… Escape to cancel")
                                                color: theme.accent
                                            }
                                        }
                                    }
                                    Label {
                                        objectName: "bindingMessage"
                                        Layout.fillWidth: true
                                        visible: keyBindingsSection.message !== ""
                                        text: keyBindingsSection.message
                                        wrapMode: Text.Wrap
                                        color: theme.colors.red || theme.foreground
                                    }
                                    Repeater {
                                        model: keyBindings.bindings
                                        delegate: RowLayout {
                                            required property var modelData
                                            Layout.fillWidth: true
                                            spacing: 8
                                            Label {
                                                Layout.preferredWidth: 190
                                                Layout.fillWidth: true
                                                text: modelData.name
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                Layout.preferredWidth: 80
                                                text: modelData.scope
                                                color: theme.colors.muted || theme.foreground
                                                font.pixelSize: 12
                                            }
                                            Label {
                                                objectName: "bindingSequence"
                                                Layout.preferredWidth: 100
                                                text: modelData.sequence
                                                color: theme.accent
                                                font.bold: true
                                            }
                                            Button {
                                                text: qsTr("Rebind")
                                                focusPolicy: Qt.NoFocus
                                                Material.roundedScale: theme.radius
                                                onClicked: keyBindingsSection.startCapture(modelData.id)
                                            }
                                            Button {
                                                text: qsTr("Reset")
                                                focusPolicy: Qt.NoFocus
                                                enabled: modelData.sequence !== modelData.defaultSequence
                                                Material.roundedScale: theme.radius
                                                onClicked: keyBindings.resetBinding(modelData.id)
                                            }
                                        }
                                    }

                                    Button {
                                        text: qsTr("Reset all")
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: {
                                            keyBindings.resetAll()
                                            keyBindingsSection.message = qsTr("All shortcuts are back to their defaults.")
                                        }
                                    }
                                }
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

                    // About: kept as a page and as a dialog, with roomy padding.
                    Item {
                        id: aboutPage
                        Item {
                            id: aboutFocus
                            objectName: "aboutFocus"
                            anchors.fill: parent
                        }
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

                    // TTC: Tamriel Trade Centre updater controls and output.
                    Item {
                        id: ttcPage
                        function focusContent() { ttc.focusContent() }
                        TtcView {
                            id: ttc
                            anchors.fill: parent
                        }
                    }
                }
            }
        }
    }

    // Dependencies are only known after the archives have been unpacked into
    // staging. Enter accepts, Escape cancels, declining still installs.
    Dialog {
        id: dependencyDialog
        objectName: "dependencyDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        visible: installer.confirmationPending
        title: qsTr("Install dependencies?")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 640
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        property var deps: installer.pendingDependencies
        readonly property var installedDeps: deps.filter(function (dep) {
            return dep.state === "satisfied" || dep.state === "outdated"
        })
        readonly property var toAddDeps: deps.filter(function (dep) { return dep.state === "missing" })
        readonly property var unresolvedDeps: deps.filter(function (dep) { return dep.state === "unresolved" })

        onOpened: dependencyArea.forceActiveFocus()

        Flickable {
            id: dependencyArea
            objectName: "dependencyArea"
            implicitWidth: 500
            implicitHeight: Math.min(360, dependencyColumn.implicitHeight + 8)
            clip: true
            contentWidth: width
            contentHeight: dependencyColumn.implicitHeight
            ScrollBar.vertical: ScrollBar {
                objectName: "dependencyScrollBar"
                policy: ScrollBar.AsNeeded
            }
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
                        Label { text: "✓"; color: theme.accent; font.bold: true }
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

        footer: Item {
            implicitHeight: dependencyFooter.implicitHeight + 20
            RowLayout {
                id: dependencyFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                Layout.minimumWidth: 0
                LayoutMirroring.enabled: win.rightToLeft
                LayoutMirroring.childrenInherit: true
                Button {
                    id: dependencyCancelButton
                    objectName: "dependencyCancelButton"
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: 120
                    text: qsTr("Cancel")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: installer.cancelConfirmation()
                    contentItem: Label {
                        text: dependencyCancelButton.text
                        font: dependencyCancelButton.font
                        color: theme.foreground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                }
                Item { Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.preferredWidth: 0 }
                Button {
                    id: dependencyDeclineButton
                    objectName: "dependencyDeclineButton"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: 240
                    text: qsTr("Install without dependencies")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: installer.confirmWithoutDependencies()
                    contentItem: Label {
                        text: dependencyDeclineButton.text
                        font: dependencyDeclineButton.font
                        color: theme.foreground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                }
                Button {
                    id: dependencyConfirmButton
                    objectName: "dependencyConfirmButton"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: 240
                    text: qsTr("Install with dependencies")
                    highlighted: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: installer.confirmWithDependencies()
                    background: Rectangle { color: theme.accent; radius: Math.min(4, theme.radius) }
                    contentItem: Label {
                        text: dependencyConfirmButton.text
                        font: dependencyConfirmButton.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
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
        onClosed: { win.firstRunDismissed = true; win.focusSidebar() }

        Label {
            id: firstRunMessage
            objectName: "firstRunMessage"
            width: 410
            wrapMode: Text.Wrap
            LayoutMirroring.enabled: win.rightToLeft
            text: qsTr("Set the ESO add-on folder and your backup folder in Settings before using MMO Addon Manager.")
        }
        footer: Item {
            implicitHeight: firstRunFooter.implicitHeight + 20
            RowLayout {
                id: firstRunFooter
                anchors.fill: parent
                anchors.margins: 10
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
                    onClicked: { firstRun.close(); win.openSection(4) }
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
                model: keyBindings.bindings
                delegate: RowLayout {
                    required property var modelData
                    spacing: 16
                    Label {
                        Layout.preferredWidth: 90
                        text: modelData.sequence
                        color: theme.accent
                        font.bold: true
                    }
                    Label {
                        Layout.preferredWidth: 150
                        text: modelData.scope
                        color: theme.colors.muted || theme.foreground
                        font.pixelSize: 12
                    }
                    Label { text: modelData.name }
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
        padding: 32
        title: qsTr("About MMO Addon Manager")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 460
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        ColumnLayout {
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                objectName: "aboutText"
                Layout.preferredWidth: 396
                Layout.maximumWidth: 396
                wrapMode: Text.Wrap
                text: qsTr("MMO Addon Manager — developed by UriX3 · https://uritechlab.com · © 2026 · Apache-2.0")
            }
            Label {
                objectName: "aboutVersion"
                text: qsTr("Version %1").arg(Qt.application.version)
                color: theme.colors.muted || theme.foreground
            }
            // Twenty pixels of breathing room between the attribution and the
            // bottom button row, even in a small window.
            Item { Layout.preferredHeight: 20 }
        }
        footer: Item {
            implicitHeight: aboutFooter.implicitHeight + 20
            RowLayout {
                id: aboutFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 12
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

    // PTS offer after enabling the toggle. Skipping or copying is remembered
    // only when the permanent checkbox is ticked.
    Dialog {
        id: ptsCopyDialog
        objectName: "ptsCopyDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Copy add-ons to PTS?")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 520
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        ColumnLayout {
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                Layout.preferredWidth: 470
                Layout.maximumWidth: 470
                wrapMode: Text.Wrap
                text: qsTr("Do you want to copy your current add-ons and SavedVariables to the PTS folder? Your current server folder is left unchanged.")
            }
            CheckBox {
                id: ptsCopyPermanent
                objectName: "ptsCopyPermanent"
                text: qsTr("Make this a permanent choice (undo in Settings)")
            }
        }
        footer: Item {
            implicitHeight: ptsCopyFooter.implicitHeight + 20
            RowLayout {
                id: ptsCopyFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                LayoutMirroring.enabled: win.rightToLeft
                LayoutMirroring.childrenInherit: true
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "ptsCopySkipButton"
                    text: qsTr("Skip")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: {
                        backend.answerPtsCopy(false, ptsCopyPermanent.checked)
                        ptsCopyDialog.close()
                    }
                }
                Button {
                    id: ptsCopyConfirmButton
                    objectName: "ptsCopyConfirmButton"
                    text: qsTr("Copy")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: {
                        backend.answerPtsCopy(true, ptsCopyPermanent.checked)
                        ptsCopyDialog.close()
                    }
                    contentItem: Label {
                        text: ptsCopyConfirmButton.text
                        font: ptsCopyConfirmButton.font
                        color: theme.accent
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    // Asked after a successful copy, unless a permanent switch choice exists.
    Dialog {
        id: ptsSwitchDialog
        objectName: "ptsSwitchDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        title: qsTr("Switch to PTS?")
        Overlay.modal: Rectangle { color: theme.light ? "#66000000" : "#99000000" }
        Material.roundedScale: theme.radius
        implicitWidth: 520
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        ColumnLayout {
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                Layout.preferredWidth: 470
                Layout.maximumWidth: 470
                wrapMode: Text.Wrap
                text: qsTr("Your add-ons are now in the PTS folder. Switch MMO Addon Manager to PTS?")
            }
            CheckBox {
                id: ptsSwitchPermanent
                objectName: "ptsSwitchPermanent"
                text: qsTr("Make this a permanent choice (undo in Settings)")
            }
        }
        footer: Item {
            implicitHeight: ptsSwitchFooter.implicitHeight + 20
            RowLayout {
                id: ptsSwitchFooter
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                LayoutMirroring.enabled: win.rightToLeft
                LayoutMirroring.childrenInherit: true
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "ptsSwitchStayButton"
                    text: qsTr("Stay on current server")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: {
                        backend.answerPtsSwitch(false, ptsSwitchPermanent.checked)
                        ptsSwitchDialog.close()
                    }
                }
                Button {
                    id: ptsSwitchConfirmButton
                    objectName: "ptsSwitchConfirmButton"
                    text: qsTr("Switch to PTS")
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: {
                        backend.answerPtsSwitch(true, ptsSwitchPermanent.checked)
                        ptsSwitchDialog.close()
                    }
                    contentItem: Label {
                        text: ptsSwitchConfirmButton.text
                        font: ptsSwitchConfirmButton.font
                        color: theme.accent
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
