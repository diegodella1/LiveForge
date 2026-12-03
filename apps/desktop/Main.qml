import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQml.Models
import LiveForge 1.0

ApplicationWindow {
    id: window
    width: 1440
    height: 880
    minimumWidth: 960
    minimumHeight: 660
    visible: true
    title: "LiveForge " + liveforgeVersion + " — " + studio.projectName
    color: "#131713"
    font.family: "Inter"
    font.pixelSize: 14
    palette.window: surface
    palette.windowText: ink
    palette.base: "#23262c"
    palette.text: ink
    palette.button: "#2a2e35"
    palette.buttonText: ink
    palette.highlight: green
    palette.highlightedText: "#131619"

    readonly property color ink: "#f2f2f4"
    readonly property color dim: "#b5beb6"
    readonly property color surface: "#1c211d"
    readonly property color edge: "#343d36"
    readonly property color green: "#a6e8ca"
    readonly property color red: "#ffafa6"
    readonly property var sceneInputs: ["Color bars", "Black", "Clip", "Camera A", "Camera B"]
    readonly property var names: sceneInputs.concat(["Scene A"])
    readonly property var switcherSources: names.map((name, slot) => ({
            name, slot,
            state: slot === 2 ? studio.sourceState :
                   slot === 3 || slot === 4 ? studio.cameraInputs[slot - 3].state : ""
        }))
        .concat([{ name: "Scene B", slot: 12 }], studio.mediaInputs.filter(input => input.loaded))
    function openCameras(slot: int) {
        cameraSlot.currentIndex = slot
        deviceList.model = studio.cameras()
        camerasDialog.open()
    }
    property bool showLibrary: false
    property string selectedMediaId: ""
    readonly property int selectedMediaRow: studio.mediaInputs.findIndex(input => input.id === selectedMediaId)
    readonly property var selectedMedia: selectedMediaRow < 0 ? null : studio.mediaInputs[selectedMediaRow]
    readonly property int loadedMediaCount: studio.mediaInputs.filter(input => input.loaded).length
    function chooseMedia(slot: int) {
        const entry = studio.mediaInputs.find(input => input.slot === slot)
        if (entry) {
            selectedMediaId = entry.id
            mediaName.text = entry.name
        }
    }
    property bool manualControls: false

    function inputActions(slot: int): var {
        if (slot === 5 || slot === 12) {
            const canEdit = !studio.transitioning && studio.program !== slot
            return [
                { label: "Edit scene…", enabled: canEdit, run: () => {
                    studio.editScene(slot === 12 ? 1 : 0)
                    sceneDialog.open()
                }},
                { label: "Layers…", enabled: canEdit, run: () => {
                    studio.editScene(slot === 12 ? 1 : 0)
                    layersDialog.open()
                }}
            ]
        }
        if (slot === 3 || slot === 4)
            return [{ label: "Camera settings…", enabled: true, run: () => window.openCameras(slot - 3) }]

        if (slot === 2) {
            const playing = studio.sourceState === "Clip playing"
            return [
                { label: "Open clip…", enabled: !studio.playlistRunning, run: () => clipDialog.open() },
                { label: playing ? "Pause clip" : "Play clip",
                  enabled: !studio.playlistRunning && ["Clip playing", "Clip paused", "Clip ended"].includes(studio.sourceState),
                  run: () => studio.playClip(!playing) }
            ]
        }

        const input = studio.mediaInputs.find(entry => entry.slot === slot)
        if (!input)
            return []
        const actions = [
            { label: "Change source…", enabled: !input.replacing, run: () => window.openSourceEditor(input.id) },
            { label: "Manage in library…", enabled: true, run: () => {
                window.chooseMedia(slot)
                window.showLibrary = true
            }}
        ]
        if (!input.image && !input.web) {
            const playing = input.state === "Playing"
            actions.push({ label: playing ? "Pause video" : "Play video", enabled: input.available,
                           run: () => studio.playMediaInput(slot, !playing) })
        }
        return actions
    }

    function openInputActions(slot: int, anchor: Item) {
        if (window.inputActions(slot).length === 0)
            return
        inputMenu.slot = slot
        inputMenu.popup(anchor, 0, anchor.height + 4)
    }

    function openSourceEditor(id: string) {
        changeSourceDialog.inputId = id
        changeSourceDialog.open()
    }

    readonly property var layerSources: sceneInputs.map((name, slot) => ({ name, slot }))
        .concat(studio.mediaInputs.filter(input => input.loaded))
    function inputLabel(slot: int): string {
        if (slot < names.length)
            return names[slot]
        if (slot === 12)
            return "Scene B"
        const item = studio.mediaInputs.find(input => input.slot === slot)
        return item ? item.name : "Unavailable"
    }
    property bool closing: false
    property string outputDisplayName: ""
    readonly property var displays: Qt.application.screens
    readonly property var displayNames: Array.from(displays, display => display.name)
    readonly property bool programRecording: studio.recordState !== "Idle" && studio.recordState !== "Error"
    readonly property bool backupRecording: studio.backupRecordState !== "Idle" && studio.backupRecordState !== "Error"
    readonly property bool isoRecording: studio.isoState !== "Idle" && studio.isoState !== "Error"

    onClosing: function(close) {
        if (!closing && (programRecording || backupRecording || isoRecording || studio.streaming)) {
            close.accepted = false
            exitDialog.open()
        } else {
            programDisplay.close()
        }
    }

    onDisplaysChanged: {
        if (programDisplay.visible && !displayNames.includes(outputDisplayName))
            programDisplay.close()
    }

    function saveProject() {
        if (studio.hasProject)
            studio.saveCurrentProject()
        else
            saveProjectDialog.open()
    }

    function openProgramDisplay(index: int) {
        const target = displays[index]
        if (!target)
            return
        outputDisplayName = target.name
        programDisplay.screen = target
        programDisplay.showFullScreen()
    }

    Connections {
        target: studio
        function onStatusChanged() {
            if (window.closing && !window.programRecording && !window.backupRecording && !window.isoRecording)
                Qt.callLater(window.close)
        }
    }

    component ActionButton: Button {
        id: button
        property bool accent: false
        property bool compact: false
        property bool live: false
        implicitHeight: compact ? 34 : 42
        leftPadding: compact ? 12 : 16
        rightPadding: leftPadding
        contentItem: Text {
            text: button.text
            color: !button.enabled ? "#92949d" : button.live ? window.red :
                   button.accent ? "#171a18" : window.ink
            font.pixelSize: 14
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 8
            color: !button.enabled ? "#25262b" :
                   button.live ? (button.down ? "#543632" : "#382726") :
                   button.accent ? (button.down ? "#a3c7b1" : "#d2f3df") :
                   button.down ? "#32343c" : button.hovered ? "#2a2c34" : window.surface
            border.color: button.activeFocus ? window.green : button.live ? window.red : window.edge
            border.width: button.activeFocus ? 2 : 1
        }
    }

    component EditorField: TextField {
        id: field
        implicitHeight: 34
        color: window.ink
        placeholderTextColor: window.dim
        selectionColor: window.green
        selectedTextColor: "#171a18"
        background: Rectangle {
            radius: 6
            color: "#24262c"
            border.color: field.activeFocus ? window.green : window.edge
        }
    }

    component LevelMeter: ProgressBar {
        id: meter
        background: Rectangle { implicitHeight: 6; radius: 3; color: window.edge }
        contentItem: Item {
            Rectangle {
                width: parent.width * meter.visualPosition
                height: parent.height
                radius: 3
                color: meter.value > 0.97 ? window.red : window.green
            }
        }
    }

    component DeskMenu: Menu {
        width: 234
        padding: 5
        x: parent ? parent.width - width : 0
        y: parent ? parent.height + 5 : 0
        background: Rectangle {
            radius: 9
            color: window.surface
            border.color: window.edge
        }
    }

    component InputChoice: MenuItem {
        id: choice
        implicitHeight: 42
        leftPadding: 12
        rightPadding: 12
        contentItem: Label {
            text: choice.text
            color: choice.enabled ? window.ink : window.dim
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 6
            color: choice.highlighted ? "#2a3430" : "transparent"
        }
    }

    component SourceTile: Button {
        id: tile
        required property var input
        readonly property bool onProgram: input.slot === studio.program
        readonly property bool inPreview: input.slot === studio.preview
        readonly property bool canPreview: input.loaded === undefined || input.available || onProgram || inPreview
        implicitWidth: 115
        implicitHeight: 62
        padding: 9
        Accessible.name: sourceStatus.text ? sourceName.text + ", " + sourceStatus.text : sourceName.text
        onClicked: {
            if (!canPreview)
                return
            if (input.slot === 5 || input.slot === 12)
                studio.editScene(input.slot === 12 ? 1 : 0)
            else
                studio.select(input.slot)
        }
        onDoubleClicked: window.openInputActions(input.slot, tile)
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: window.openInputActions(tile.input.slot, tile)
        }
        background: Rectangle {
            radius: 7
            color: tile.onProgram ? "#392725" : tile.inPreview ? "#243b2e" :
                   tile.hovered ? "#303b32" : "#252d26"
            border.color: tile.onProgram ? window.red : tile.inPreview ? window.green : window.edge
            border.width: tile.activeFocus ? 2 : 1
        }
        contentItem: Column {
            spacing: 1
            Label {
                id: sourceName
                width: parent.width
                text: tile.input.name
                color: tile.canPreview ? window.ink : window.dim
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Label {
                id: sourceStatus
                width: parent.width
                text: tile.onProgram && tile.inPreview ? "Program + Preview" :
                      tile.onProgram ? "Program" : tile.input.replacing ? "Preparing replacement" :
                      tile.inPreview ? "Preview" : tile.input.state || ""
                color: tile.onProgram ? window.red : tile.inPreview ? window.green : window.dim
                font.pixelSize: 11
                elide: Text.ElideRight
            }
        }
    }

    component MonitorCard: Rectangle {
        id: card
        required property bool program
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 150
        color: window.surface
        border.color: window.edge
        radius: 12

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: card.program ? "PROGRAM" : "PREVIEW"
                    font.letterSpacing: 1.25
                    font.pixelSize: 11
                    color: card.program ? window.red : window.green
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideRight
                    text: card.program && studio.blackedOut ? "Fade to black" :
                          card.program && studio.transitioning ? "Transitioning" :
                          window.inputLabel(card.program ? studio.program : studio.preview)
                    color: window.ink
                    font.weight: Font.DemiBold
                    font.pixelSize: 16
                }
            }
            VideoMonitor {
                Layout.fillHeight: true
                Layout.fillWidth: true
                program: card.program
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            RowLayout {
                spacing: 8
                Label {
                    text: "LiveForge"
                    color: window.ink
                    font.pixelSize: 24
                    font.weight: Font.DemiBold
                }
                Label {
                    text: liveforgeVersion
                    color: window.dim
                    font.pixelSize: 12
                }
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 8
                text: studio.projectName
                color: window.dim
                elide: Text.ElideRight
            }
            ActionButton {
                compact: true
                text: "Project"
                onClicked: projectMenu.open()
                DeskMenu {
                    id: projectMenu
                    InputChoice { text: "Open…"; onTriggered: openProjectDialog.open() }
                    InputChoice { text: "Save"; onTriggered: window.saveProject() }
                    InputChoice { text: "Save as…"; onTriggered: saveProjectDialog.open() }
                    InputChoice {
                        text: "Open previous revision"
                        enabled: studio.hasProject
                        onTriggered: studio.openPreviousProject()
                    }
                    MenuSeparator {}
                    InputChoice {
                        text: "Check media files…"
                        onTriggered: {
                            mediaCheck.model = studio.checkMediaFiles()
                            mediaDialog.open()
                        }
                    }
                }
            }
            ActionButton {
                compact: true
                text: "Tools"
                onClicked: toolsMenu.open()
                DeskMenu {
                    id: toolsMenu
                    InputChoice {
                        text: programDisplay.visible ? "Close Program display" : "Program display…"
                        onTriggered: {
                            if (programDisplay.visible)
                                programDisplay.close()
                            else {
                                displayChoice.currentIndex = Math.max(0, Array.from(window.displays).findIndex(
                                    display => display.name !== window.screen.name))
                                displayDialog.open()
                            }
                        }
                    }
                    InputChoice {
                        text: "Camera assignments…"
                        onTriggered: window.openCameras(studio.preview === 4 ? 1 : 0)
                    }
                    InputChoice {
                        text: studio.playlistRunning ? "Playlist · " + (studio.playlistIndex + 1) : "Playlist…"
                        onTriggered: playlistDialog.open()
                    }
                    InputChoice { text: "Transition settings…"; onTriggered: transitionDialog.open() }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12
            MonitorCard { program: false }
            MonitorCard { program: true }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            ActionButton {
                text: "Cut"
                accent: true
                enabled: !studio.playlistRunning && !studio.transitioning && studio.preview !== studio.program
                onClicked: studio.take()
            }
            ActionButton {
                text: "Fade"
                Accessible.description: studio.fadeMilliseconds + " milliseconds"
                enabled: !studio.playlistRunning && !studio.transitioning && studio.preview !== studio.program
                onClicked: studio.take(studio.fadeMilliseconds)
                ToolTip.visible: hovered
                ToolTip.text: studio.fadeMilliseconds + " ms"
            }
            ActionButton {
                compact: true
                text: "T-bar"
                accent: window.manualControls
                onClicked: {
                    if (window.manualControls && manualSlider.value > 0) {
                        studio.moveTBar(0)
                        manualSlider.value = 0
                    }
                    window.manualControls = !window.manualControls
                }
            }
            Slider {
                id: manualSlider
                Layout.preferredWidth: 112
                visible: window.manualControls
                from: 0
                to: 1
                value: 0
                enabled: !studio.playlistRunning && (studio.preview !== studio.program || value > 0)
                Accessible.name: "Manual transition"
                onMoved: {
                    studio.moveTBar(value)
                    if (value >= 1 && !studio.transitioning)
                        value = 0
                }
            }
            Item { Layout.fillWidth: true }
            ActionButton {
                compact: true
                text: studio.blackedOut ? "Restore Program" : "Fade to black"
                live: studio.blackedOut
                onClicked: studio.toggleBlackout()
            }
            LevelMeter {
                Layout.preferredWidth: 64
                value: studio.peak
                Accessible.name: "Master peak"
            }
            ActionButton {
                compact: true
                text: studio.microphoneState === "Live" ? "Audio · Mic live" :
                      studio.microphoneState === "Starting" ? "Audio · Starting" : "Audio…"
                accent: studio.microphoneState === "Live"
                onClicked: micDialog.open()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 126
            visible: !window.showLibrary
            color: window.surface
            border.color: window.edge
            radius: 10

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 6
                RowLayout {
                    Layout.preferredHeight: 34
                    Label {
                        text: "Inputs"
                        color: window.ink
                        font.weight: Font.DemiBold
                    }
                    Item { Layout.fillWidth: true }
                    ActionButton {
                        id: inputSettingsButton
                        objectName: "liveforgeInputSettingsButton"
                        compact: true
                        visible: window.inputActions(studio.preview).length > 0
                        text: "Input settings…"
                        Accessible.description: window.inputLabel(studio.preview)
                        onClicked: window.openInputActions(studio.preview, inputSettingsButton)
                    }
                }
                ListView {
                    id: sourceStrip
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    orientation: ListView.Horizontal
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    spacing: 7
                    model: window.switcherSources
                    ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
                    delegate: SourceTile {
                        required property var modelData
                        input: modelData
                        width: Math.max(109, Math.floor((sourceStrip.width - 42) / 7))
                    }
                }
            }
        }
        Rectangle {
            id: libraryPanel
            Layout.fillWidth: true
            Layout.preferredHeight: 190
            visible: window.showLibrary
            color: window.surface
            border.color: window.edge
            radius: 10

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                RowLayout {
                    Label {
                        text: "Media library"
                        color: window.ink
                        font.weight: Font.DemiBold
                    }
                    Item { Layout.fillWidth: true }
                    Label {
                        text: window.loadedMediaCount + " of 4 loaded"
                        color: window.dim
                    }
                    ActionButton {
                        compact: true
                        text: "Close"
                        onClicked: window.showLibrary = false
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 4
                        EditorField {
                            id: mediaSearch
                            Layout.fillWidth: true
                            placeholderText: "Find a video, image or page"
                            Accessible.name: "Search media library"
                        }
                        ListView {
                            id: mediaList
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            model: studio.mediaInputs.filter(input =>
                                input.name.toLowerCase().includes(mediaSearch.text.trim().toLowerCase()))
                            ScrollBar.vertical: ScrollBar {}
                            delegate: ItemDelegate {
                                id: mediaRow
                                required property var modelData
                                readonly property string displayStatus: modelData.replacing ?
                                    "Preparing replacement" : modelData.state
                                width: ListView.view.width
                                highlighted: window.selectedMediaId === modelData.id
                                text: modelData.name
                                Accessible.description: displayStatus
                                background: Rectangle {
                                    radius: 6
                                    color: mediaRow.highlighted ? "#22352e" :
                                           mediaRow.hovered ? "#303139" : "transparent"
                                    border.color: mediaRow.activeFocus ? window.green : "transparent"
                                }
                                contentItem: RowLayout {
                                    Label {
                                        Layout.fillWidth: true
                                        text: mediaRow.text
                                        color: window.ink
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        text: mediaRow.displayStatus
                                        color: mediaRow.highlighted ? window.green : window.dim
                                    }
                                }
                                onClicked: window.chooseMedia(modelData.slot)
                            }
                            Label {
                                anchors.centerIn: parent
                                visible: mediaList.count === 0
                                text: studio.mediaInputs.length ? "No matching inputs" : "Add a video, image or page"
                                color: window.dim
                            }
                        }
                    }
                    Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: window.edge }
                    ColumnLayout {
                        Layout.preferredWidth: Math.min(470, libraryPanel.width * 0.57)
                        Layout.fillHeight: true
                        spacing: 6
                        Label {
                            text: "Select a file to inspect it"
                            color: window.dim
                            visible: !window.selectedMedia
                        }
                        RowLayout {
                            visible: window.selectedMedia !== null
                            EditorField {
                                id: mediaName
                                Layout.fillWidth: true
                                maximumLength: 80
                                Accessible.name: "Media name"
                                onAccepted: if (window.selectedMedia) studio.renameMediaInput(window.selectedMedia.slot, text)
                            }
                            ActionButton {
                                compact: true
                                text: "Rename"
                                enabled: window.selectedMedia !== null && mediaName.text.trim().length > 0 &&
                                         mediaName.text.trim() !== window.selectedMedia.name
                                onClicked: studio.renameMediaInput(window.selectedMedia.slot, mediaName.text)
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: window.selectedMedia !== null
                            text: window.selectedMedia ? (window.selectedMedia.web ? "Browser" :
                                  window.selectedMedia.image ? "Image" : "Video") + "  ·  " + window.selectedMedia.path : ""
                            color: window.dim
                            elide: Text.ElideMiddle
                            id: mediaPath
                            HoverHandler { id: pathHover }
                            ToolTip.visible: pathHover.hovered && truncated
                            ToolTip.text: mediaPath.text
                        }
                        RowLayout {
                            visible: window.selectedMedia !== null
                            ActionButton {
                                objectName: "liveforgeMediaPreview"
                                compact: true
                                text: window.selectedMedia && window.selectedMedia.loaded ? "Send to Preview" : "Load to Preview"
                                accent: true
                                enabled: window.selectedMedia !== null && (window.selectedMedia.loaded ?
                                         window.selectedMedia.available : window.selectedMedia.state !== "Missing" && window.loadedMediaCount < 4)
                                onClicked: {
                                    const slot = window.selectedMedia.slot
                                    if (studio.setMediaInputLoaded(slot, true) && window.selectedMedia.available)
                                        studio.select(slot)
                                }
                            }
                            ActionButton {
                                compact: true
                                text: window.selectedMedia && window.selectedMedia.state === "Playing" ? "Pause" : "Play"
                                visible: window.selectedMedia !== null && window.selectedMedia.loaded &&
                                         !window.selectedMedia.image && !window.selectedMedia.web
                                enabled: window.selectedMedia !== null && window.selectedMedia.available
                                onClicked: studio.playMediaInput(window.selectedMedia.slot, window.selectedMedia.state !== "Playing")
                            }
                            ActionButton {
                                compact: true
                                text: "Reload"
                                visible: window.selectedMedia !== null && window.selectedMedia.loaded && window.selectedMedia.web
                                onClicked: studio.reloadWebInput(window.selectedMedia.slot)
                            }
                            ActionButton {
                                compact: true
                                text: "Manage…"
                                onClicked: mediaMenu.open()
                                Menu {
                                    id: mediaMenu
                                    MenuItem {
                                        text: "Change source…"
                                        enabled: window.selectedMedia !== null && !window.selectedMedia.replacing
                                        onTriggered: window.openSourceEditor(window.selectedMedia.id)
                                    }
                                    MenuItem {
                                        text: "Duplicate entry"
                                        onTriggered: window.chooseMedia(studio.duplicateMediaInput(window.selectedMedia.slot))
                                    }
                                    MenuItem {
                                        text: "Move up"
                                        enabled: window.selectedMediaRow > 0
                                        onTriggered: studio.moveMediaInput(window.selectedMedia.slot, -1)
                                    }
                                    MenuItem {
                                        text: "Move down"
                                        enabled: window.selectedMediaRow >= 0 && window.selectedMediaRow + 1 < studio.mediaInputs.length
                                        onTriggered: studio.moveMediaInput(window.selectedMedia.slot, 1)
                                    }
                                    MenuSeparator {}
                                    MenuItem {
                                        text: "Unload source"
                                        enabled: window.selectedMedia !== null && window.selectedMedia.loaded
                                        onTriggered: studio.setMediaInputLoaded(window.selectedMedia.slot, false)
                                    }
                                    MenuItem {
                                        text: "Remove from library"
                                        onTriggered: studio.removeMediaInput(window.selectedMedia.slot)
                                    }
                                }
                            }
                        }
                        Item { Layout.fillHeight: true }
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            ActionButton {
                accent: true
                text: "Add input…"
                onClicked: addInputMenu.open()
                Menu {
                    id: addInputMenu
                    objectName: "liveforgeAddInputMenu"
                    width: 192
                    x: 0
                    y: -height - 6
                    padding: 6
                    background: Rectangle {
                        radius: 10
                        color: window.surface
                        border.color: window.edge
                    }
                    InputChoice {
                        text: "Camera…"
                        onTriggered: window.openCameras(studio.preview === 4 ? 1 : 0)
                    }
                    InputChoice {
                        text: "Video files…"
                        onTriggered: { inputBankFiles.kind = "Video"; inputBankFiles.open() }
                    }
                    InputChoice {
                        text: "Images…"
                        onTriggered: { inputBankFiles.kind = "Image"; inputBankFiles.open() }
                    }
                    MenuSeparator {}
                    InputChoice {
                        text: "Web page…"
                        enabled: studio.htmlAvailable
                        onTriggered: {
                            webAddressDialog.inputId = ""
                            webAddress.text = ""
                            webAddressDialog.open()
                        }
                    }
                    InputChoice {
                        text: "Local HTML…"
                        enabled: studio.htmlAvailable
                        onTriggered: { inputBankFiles.kind = "HTML"; inputBankFiles.open() }
                    }
                }
            }
            ActionButton {
                compact: true
                text: "Library"
                accent: window.showLibrary
                onClicked: window.showLibrary = !window.showLibrary
            }
            Item { Layout.fillWidth: true }
            ActionButton {
                compact: true
                text: studio.overlayState === "Graphic on air" ? "Graphics · Live" :
                      studio.overlayState === "Graphic ready" ? "Graphics · Ready" : "Graphics"
                live: studio.overlayState === "Graphic on air"
                onClicked: graphicsMenu.open()
                DeskMenu {
                    id: graphicsMenu
                    y: -height - 6
                    InputChoice { text: "Open graphic…"; onTriggered: pngDialog.open() }
                    InputChoice {
                        text: studio.overlayState === "Graphic on air" ? "Hide graphic" : "Take graphic"
                        enabled: studio.overlayState === "Graphic ready" || studio.overlayState === "Graphic on air"
                        onTriggered: studio.setOverlay(studio.overlayState !== "Graphic on air")
                    }
                }
            }
            ActionButton {
                compact: true
                readonly property var activeRecordings: [
                    window.programRecording ? "A" : "", window.backupRecording ? "B" : "", window.isoRecording ? "ISO" : ""
                ].filter(name => name.length > 0)
                text: activeRecordings.length ? "Recording · " + activeRecordings.join(" / ") : "Record"
                live: activeRecordings.length > 0
                onClicked: recordMenu.open()
                DeskMenu {
                    id: recordMenu
                    y: -height - 6
                    InputChoice {
                        text: studio.recordState === "Finalizing" ? "Finalizing recorder A" :
                              window.programRecording ? "Stop recorder A" : "Record Program…"
                        enabled: studio.recordState !== "Finalizing"
                        onTriggered: window.programRecording ? studio.stopRecording() : recordDialog.open()
                    }
                    InputChoice {
                        text: studio.backupRecordState === "Finalizing" ? "Finalizing recorder B" :
                              window.backupRecording ? "Stop recorder B" : "Record backup…"
                        enabled: studio.backupRecordState !== "Finalizing"
                        onTriggered: window.backupRecording ? studio.stopBackupRecording() : backupAudioDialog.open()
                    }
                    InputChoice {
                        text: studio.isoState === "Finalizing" ? "Finalizing ISO" :
                              window.isoRecording ? "Stop ISO" : "Record source (ISO)…"
                        enabled: studio.isoState !== "Finalizing"
                        onTriggered: window.isoRecording ? studio.stopIso() : isoSourceDialog.open()
                    }
                }
            }
            ActionButton {
                compact: true
                text: live && studio.streamRetryCount > 0 && studio.streamState !== "Sending"
                      ? "Cancel retry · " + studio.streamRetryCount :
                      studio.streamState === "Starting" ? "Cancel stream" : live ? "Stop stream" : "Stream…"
                live: studio.streaming
                onClicked: live ? studio.stopStreaming() : streamDialog.open()
            }
        }
        Label {
            readonly property var failures: [["Recorder A", studio.recordState], ["Recorder B", studio.backupRecordState],
                                              ["ISO", studio.isoState], ["Stream", studio.streamState]]
                .filter(output => output[1] === "Error").map(output => output[0])
            Layout.fillWidth: true
            visible: studio.notice.length > 0 || failures.length > 0
            text: studio.notice || "Output error · " + failures.join(", ")
            color: window.red
            wrapMode: Text.Wrap
        }
    }

    DeskMenu {
        id: inputMenu
        objectName: "liveforgeInputActions"
        property int slot: -1
        Instantiator {
            model: window.inputActions(inputMenu.slot)
            delegate: InputChoice {
                required property var modelData
                text: modelData.label
                enabled: modelData.enabled
                onTriggered: modelData.run()
            }
            onObjectAdded: (index, item) => inputMenu.insertItem(index, item)
            onObjectRemoved: (index, item) => inputMenu.removeItem(item)
        }
    }

    Window {
        id: programDisplay
        title: "LiveForge Program"
        objectName: "liveforgeProgramDisplay"
        transientParent: null
        visible: false
        color: "black"
        flags: Qt.Window | Qt.FramelessWindowHint
        onVisibleChanged: studio.setProgramDisplayActive(visible)
        VideoMonitor {
            anchors.fill: parent
            program: true
            fullResolution: true
        }
        Shortcut {
            sequence: "Escape"
            onActivated: programDisplay.close()
        }
        onClosing: window.outputDisplayName = ""
    }

    Dialog {
        id: displayDialog
        anchors.centerIn: parent
        width: 400
        title: "Program display"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: window.openProgramDisplay(displayChoice.currentIndex)
        contentItem: ColumnLayout {
            Label { text: "Choose a monitor for Program. Press Esc to close." }
            ComboBox {
                id: displayChoice
                Layout.fillWidth: true
                model: window.displayNames
                Accessible.name: "Program display monitor"
            }
        }
    }

    Shortcut { sequences: [StandardKey.Save]; onActivated: window.saveProject() }
    Shortcut { sequences: [StandardKey.SaveAs]; onActivated: saveProjectDialog.open() }
    Shortcut { sequences: [StandardKey.Open]; onActivated: openProjectDialog.open() }
    Shortcut { sequence: "Ctrl+Return"; onActivated: studio.take() }
    Shortcut { sequence: "Ctrl+Shift+Return"; onActivated: studio.take(studio.fadeMilliseconds) }
    FileDialog {
        id: openProjectDialog
        title: "Open a LiveForge project"
        nameFilters: ["LiveForge project (*.lfproject)"]
        onAccepted: studio.openProject(selectedFile)
    }
    FileDialog {
        id: saveProjectDialog
        title: "Save LiveForge project"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "lfproject"
        nameFilters: ["LiveForge project (*.lfproject)"]
        onAccepted: studio.saveProject(selectedFile)
    }
    FileDialog {
        id: clipDialog
        title: "Open a local clip"
        onAccepted: { studio.loadClip(selectedFile); studio.select(2) }
    }
    Dialog {
        id: transitionDialog
        anchors.centerIn: parent
        width: 400
        title: "Transitions"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            fadeTime.value = studio.fadeMilliseconds
            fadeAudio.checked = studio.blackoutAudio
        }
        onAccepted: studio.configureTransitions(fadeTime.value, fadeAudio.checked)
        contentItem: ColumnLayout {
            Label { text: "Auto fade duration in milliseconds" }
            SpinBox {
                id: fadeTime
                from: 100
                to: 3000
                stepSize: 10
                editable: true
                Accessible.name: "Auto fade duration"
            }
            CheckBox {
                id: fadeAudio
                enabled: !studio.blackedOut
                text: "Fade Program audio with fade to black"
            }
        }
    }
    Dialog {
        id: mediaDialog
        anchors.centerIn: parent
        width: 620
        title: "Project media files"
        standardButtons: Dialog.Close
        contentItem: ColumnLayout {
            spacing: 10
            Label { text: "File availability" }
            ListView {
                id: mediaCheck
                Layout.fillWidth: true
                Layout.preferredHeight: 260
                clip: true
                ScrollBar.vertical: ScrollBar {}
                delegate: Column {
                    required property var modelData
                    width: ListView.view.width - 16
                    spacing: 3
                    Label {
                        width: parent.width
                        text: (modelData.ready ? "Available" : "Missing or unreadable") +
                              "  ·  " + modelData.role + "  ·  " + modelData.name
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Label {
                        width: parent.width
                        text: modelData.path
                        elide: Text.ElideMiddle
                    }
                    Item { height: 8 }
                }
                Label {
                    anchors.centerIn: parent
                    text: "This project has no linked media files."
                    visible: mediaCheck.count === 0
                }
            }
            ActionButton { text: "Check again"; onClicked: mediaCheck.model = studio.checkMediaFiles() }
        }
    }
    FileDialog {
        id: inputBankFiles
        property string kind: "Video"
        title: "Add " + kind.toLowerCase() + " input"
        fileMode: FileDialog.OpenFiles
        nameFilters: kind === "Image" ? ["Images (*.png *.jpg *.jpeg *.webp *.bmp)"] :
                     kind === "HTML" ? ["HTML documents (*.html *.htm)"] :
                     ["Video (*.mp4 *.mov *.mkv *.webm *.avi *.m4v)", "All files (*)"]
        onAccepted: {
            window.showLibrary = true
            mediaSearch.clear()
            for (const file of selectedFiles) {
                const slot = studio.addMediaInput(file, false)
                if (slot >= 0) {
                    window.chooseMedia(slot)
                    if (selectedFiles.length === 1 && window.loadedMediaCount < 4 &&
                        studio.setMediaInputLoaded(slot, true) && window.selectedMedia.available)
                        studio.select(slot)
                }
            }
        }
    }
    Dialog {
        id: changeSourceDialog
        objectName: "liveforgeChangeSource"
        anchors.centerIn: parent
        width: 380
        title: "Change source"
        standardButtons: Dialog.Cancel
        property string inputId: ""
        readonly property var input: studio.mediaInputs.find(entry => entry.id === inputId)

        function chooseFile(kind: string) {
            replacementFileDialog.inputId = inputId
            replacementFileDialog.kind = kind
            close()
            replacementFileDialog.open()
        }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: changeSourceDialog.input ? changeSourceDialog.input.name : ""
                elide: Text.ElideRight
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                text: changeSourceDialog.input ? changeSourceDialog.input.path : ""
                color: window.dim
                elide: Text.ElideMiddle
            }
            ActionButton {
                Layout.fillWidth: true
                text: "Video file…"
                onClicked: changeSourceDialog.chooseFile("Video")
            }
            ActionButton {
                Layout.fillWidth: true
                text: "Image file…"
                onClicked: changeSourceDialog.chooseFile("Image")
            }
            ActionButton {
                Layout.fillWidth: true
                text: "Web page…"
                enabled: studio.htmlAvailable
                onClicked: {
                    webAddressDialog.inputId = changeSourceDialog.inputId
                    const entry = changeSourceDialog.input
                    webAddress.text = entry && entry.web && entry.path.startsWith("https://") ? entry.path : ""
                    changeSourceDialog.close()
                    webAddressDialog.open()
                }
            }
            ActionButton {
                Layout.fillWidth: true
                text: "Local HTML…"
                enabled: studio.htmlAvailable
                onClicked: changeSourceDialog.chooseFile("HTML")
            }
        }
    }
    FileDialog {
        id: replacementFileDialog
        property string inputId: ""
        property string kind: "Video"
        title: "Choose replacement " + kind.toLowerCase()
        nameFilters: kind === "HTML" ? ["HTML documents (*.html *.htm)"] :
                     kind === "Image" ? ["Images (*.png *.jpg *.jpeg *.webp *.bmp)"] :
                                        ["Videos (*.mp4 *.mov *.mkv *.webm *.avi *.m4v)", "All files (*)"]
        onAccepted: studio.changeMediaSource(inputId, selectedFile)
    }
    Dialog {
        id: webAddressDialog
        anchors.centerIn: parent
        width: 460
        title: inputId ? "Change to web page" : "Add web page"
        property string inputId: ""
        footer: DialogButtonBox {
            ActionButton {
                text: "Cancel"
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            ActionButton {
                text: webAddressDialog.inputId ? "Change source" : "Add page"
                accent: true
                enabled: studio.acceptsWebAddress(webAddress.text.trim())
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: {
            const address = webAddress.text.trim()
            if (inputId) {
                studio.changeMediaSource(inputId, address)
            } else {
                window.showLibrary = true
                mediaSearch.clear()
                const added = studio.addMediaInput(address, false)
                if (added >= 0) {
                    window.chooseMedia(added)
                    if (window.loadedMediaCount < 4 && studio.setMediaInputLoaded(added, true)
                        && window.selectedMedia.available)
                        studio.select(added)
                }
            }
        }
        contentItem: EditorField {
            id: webAddress
            placeholderText: "https://"
            Accessible.name: "HTTPS address"
        }
    }
    Dialog {
        id: sceneDialog
        anchors.centerIn: parent
        width: 390
        title: studio.sceneEditorIndex === 0 ? "Edit Scene A" : "Edit Scene B"
        modal: false
        standardButtons: Dialog.Close

        function apply() {
            studio.configureScene(sceneBackground.currentValue, sceneInset.currentValue,
                                  sceneSize.value, sceneX.value, sceneY.value, sceneOpacity.value)
        }

        contentItem: GridLayout {
            columns: 2
            rowSpacing: 10
            columnSpacing: 16
            enabled: studio.sceneEditable

            Label { text: "Background" }
            ComboBox {
                id: sceneBackground
                Layout.fillWidth: true
                model: window.layerSources
                textRole: "name"
                valueRole: "slot"
                currentIndex: window.layerSources.findIndex(input => input.slot === studio.scene.background)
                Accessible.name: "Scene background"
                onActivated: sceneDialog.apply()
            }
            Label { text: "Inset" }
            ComboBox {
                id: sceneInset
                Layout.fillWidth: true
                model: [{ name: "None", slot: -1 }].concat(window.layerSources)
                textRole: "name"
                valueRole: "slot"
                currentIndex: sceneInset.model.findIndex(input => input.slot === studio.scene.inset)
                Accessible.name: "Picture-in-picture source"
                onActivated: sceneDialog.apply()
            }
            Label { text: "Size (%)" }
            SpinBox {
                id: sceneSize
                Layout.fillWidth: true
                from: 10
                to: 65
                value: studio.scene.size
                enabled: sceneInset.currentIndex > 0
                Accessible.name: "Inset size"
                onValueModified: sceneDialog.apply()
            }
            Label { text: "Horizontal (%)" }
            SpinBox {
                id: sceneX
                Layout.fillWidth: true
                from: 0
                to: 100
                value: studio.scene.horizontal
                enabled: sceneInset.currentIndex > 0
                Accessible.name: "Inset horizontal position"
                onValueModified: sceneDialog.apply()
            }
            Label { text: "Vertical (%)" }
            SpinBox {
                id: sceneY
                Layout.fillWidth: true
                from: 0
                to: 100
                value: studio.scene.vertical
                enabled: sceneInset.currentIndex > 0
                Accessible.name: "Inset vertical position"
                onValueModified: sceneDialog.apply()
            }
            Label { text: "Opacity (%)" }
            SpinBox {
                id: sceneOpacity
                Layout.fillWidth: true
                from: 0
                to: 100
                value: studio.scene.opacity
                enabled: sceneInset.currentIndex > 0
                Accessible.name: "Inset opacity"
                onValueModified: sceneDialog.apply()
            }
        }
    }
    Dialog {
        id: layersDialog
        objectName: "liveforgeLayersDialog"
        x: Math.max(0, parent.width - width - 20)
        y: 84
        width: 425
        title: studio.sceneEditorIndex === 0 ? "Scene A layers" : "Scene B layers"
        modal: false
        standardButtons: Dialog.Close
        property int editedLayer: 0
        readonly property var settings: studio.extraLayers[editedLayer]
        readonly property var sourceChoices: [{ name: "None", slot: -1 }].concat(window.layerSources)

        function apply() {
            studio.configureLayer(editedLayer, layerSource.currentValue, extraSize.value,
                                  extraX.value, extraY.value, extraOpacity.value, extraShown.checked)
        }

        contentItem: ColumnLayout {
            enabled: studio.sceneEditable
            spacing: 12
            TabBar {
                Layout.fillWidth: true
                currentIndex: layersDialog.editedLayer
                onCurrentIndexChanged: {
                    if (currentIndex >= 0)
                        layersDialog.editedLayer = currentIndex
                }
                TabButton { text: "Layer 3" }
                TabButton { text: "Layer 4 · Top" }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                Label { text: "Source" }
                ComboBox {
                    id: layerSource
                    Layout.fillWidth: true
                    model: layersDialog.sourceChoices
                    textRole: "name"
                    valueRole: "slot"
                    currentIndex: layersDialog.sourceChoices.findIndex(input => input.slot === layersDialog.settings.source)
                    onActivated: layersDialog.apply()
                }
                Label { text: "Size (%)" }
                SpinBox { id: extraSize; from: 10; to: 100; value: layersDialog.settings.size; onValueModified: layersDialog.apply() }
                Label { text: "Horizontal (%)" }
                SpinBox { id: extraX; from: 0; to: 100; value: layersDialog.settings.x; onValueModified: layersDialog.apply() }
                Label { text: "Vertical (%)" }
                SpinBox { id: extraY; from: 0; to: 100; value: layersDialog.settings.y; onValueModified: layersDialog.apply() }
                Label { text: "Opacity (%)" }
                SpinBox { id: extraOpacity; from: 0; to: 100; value: layersDialog.settings.opacity; onValueModified: layersDialog.apply() }
            }
            RowLayout {
                CheckBox {
                    id: extraShown
                    text: "Visible"
                    checked: layersDialog.settings.visible
                    onToggled: layersDialog.apply()
                }
                Item { Layout.fillWidth: true }
                ActionButton { text: "Swap layer order"; onClicked: studio.swapLayers() }
            }
        }
    }
    FileDialog {
        id: playlistFiles
        title: "Add videos to the playlist"
        fileMode: FileDialog.OpenFiles
        onAccepted: studio.appendPlaylist(selectedFiles)
    }
    Dialog {
        id: playlistDialog
        anchors.centerIn: parent
        width: 560
        title: "Playlist"
        modal: false
        standardButtons: Dialog.Close
        contentItem: ColumnLayout {
            spacing: 12
            ListView {
                id: playlistList
                Layout.fillWidth: true
                Layout.preferredHeight: 210
                clip: true
                model: studio.playlistNames
                enabled: count > 0
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    required property int index
                    required property string modelData
                    width: ListView.view.width
                    text: modelData + (studio.playlistRunning && studio.playlistIndex === index ? " · On schedule" : "")
                    highlighted: ListView.isCurrentItem
                    onClicked: playlistList.currentIndex = index
                }
                Label {
                    anchors.centerIn: parent
                    text: "Add videos to start a playlist."
                    visible: playlistList.count === 0
                }
            }
            RowLayout {
                ActionButton { text: "Add clips…"; enabled: !studio.playlistRunning; onClicked: playlistFiles.open() }
                ActionButton {
                    text: "Move up"
                    enabled: !studio.playlistRunning && playlistList.currentIndex > 0
                    onClicked: {
                        const row = playlistList.currentIndex
                        studio.movePlaylistClip(row, row - 1)
                        playlistList.currentIndex = row - 1
                    }
                }
                ActionButton {
                    text: "Move down"
                    enabled: !studio.playlistRunning && playlistList.currentIndex >= 0 &&
                             playlistList.currentIndex < playlistList.count - 1
                    onClicked: {
                        const row = playlistList.currentIndex
                        studio.movePlaylistClip(row, row + 1)
                        playlistList.currentIndex = row + 1
                    }
                }
                ActionButton {
                    text: "Remove"
                    enabled: !studio.playlistRunning && playlistList.currentIndex >= 0
                    onClicked: studio.removePlaylistClip(playlistList.currentIndex)
                }
            }
            RowLayout {
                CheckBox {
                    text: "Repeat playlist"
                    checked: studio.playlistRepeat
                    onToggled: studio.playlistRepeat = checked
                }
                Item { Layout.fillWidth: true }
                ActionButton {
                    text: studio.playlistRunning ? "Stop to black" : "Play on Program"
                    accent: true
                    enabled: studio.playlistRunning || (playlistList.count > 0 && !studio.transitioning)
                    onClicked: {
                        if (studio.playlistRunning)
                            studio.stopPlaylist()
                        else
                            studio.startPlaylist(Math.max(0, playlistList.currentIndex))
                    }
                }
            }
        }
    }
    FileDialog {
        id: pngDialog
        title: "Open a local graphic"
        nameFilters: studio.htmlAvailable
            ? ["Graphics (*.png *.html *.htm)", "HTML documents (*.html *.htm)", "PNG images (*.png)"]
            : ["PNG images (*.png)"]
        onAccepted: studio.loadOverlay(selectedFile)
    }
    FileDialog {
        id: recordDialog
        title: "Choose a recording name and folder"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "mkv"
        nameFilters: ["Matroska video (*.mkv)"]
        onAccepted: studio.recordTo(selectedFile)
    }
    Dialog {
        id: micDialog
        objectName: "liveforgeAudioMixer"
        anchors.centerIn: parent
        width: Math.min(620, window.width - 40)
        title: "Audio mixer"
        standardButtons: Dialog.Close
        contentItem: ColumnLayout {
            spacing: 8
            RowLayout {
                Label {
                    text: "Master"
                    Layout.preferredWidth: 124
                    font.weight: Font.DemiBold
                }
                LevelMeter {
                    Layout.preferredWidth: 70
                    value: studio.peak
                    Accessible.name: "Master peak"
                }
                Slider {
                    Layout.fillWidth: true
                    from: 0
                    to: 1
                    value: 1
                    Accessible.name: "Master volume"
                    onMoved: studio.setGain(value)
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: window.edge }
            Repeater {
                model: studio.audioChannels
                delegate: RowLayout {
                    id: channel
                    required property var modelData
                    Layout.fillWidth: true
                    readonly property string slotKey: String(modelData.slot)
                    readonly property var settings: studio.audioSettings[slotKey] || { gain: 1, muted: false, follow: true }
                    Label {
                        Layout.preferredWidth: 124
                        text: channel.modelData.name
                        elide: Text.ElideRight
                    }
                    LevelMeter {
                        Layout.preferredWidth: 70
                        value: studio.audioLevels[channel.slotKey] || 0
                        Accessible.name: channel.modelData.name + " peak"
                    }
                    Slider {
                        Layout.fillWidth: true
                        from: 0
                        to: 1
                        value: channel.settings.gain
                        Accessible.name: channel.modelData.name + " volume"
                        onMoved: studio.configureInputAudio(channel.modelData.slot, value,
                                                            channel.settings.muted, channel.settings.follow)
                    }
                    ActionButton {
                        compact: true
                        Layout.preferredWidth: 68
                        text: channel.settings.muted ? "Muted" : "Mute"
                        live: channel.settings.muted
                        Accessible.name: (channel.settings.muted ? "Unmute " : "Mute ") + channel.modelData.name
                        onClicked: studio.configureInputAudio(channel.modelData.slot, channel.settings.gain,
                                                              !channel.settings.muted, channel.settings.follow)
                    }
                    CheckBox {
                        Layout.preferredWidth: 150
                        visible: channel.modelData.canFollow
                        checked: channel.settings.follow
                        text: "Follow video"
                        Accessible.name: "Follow video for " + channel.modelData.name
                        onToggled: studio.configureInputAudio(channel.modelData.slot, channel.settings.gain,
                                                              channel.settings.muted, checked)
                    }
                    Item { visible: !channel.modelData.canFollow; Layout.preferredWidth: 150 }
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: window.edge }
            RowLayout {
                spacing: 8
                ActionButton {
                    compact: true
                    text: studio.microphoneState === "Live" || studio.microphoneState === "Starting"
                        ? "Disconnect microphone" : "Connect microphone"
                    onClicked: studio.setMicrophone(studio.microphoneState !== "Live" &&
                                                     studio.microphoneState !== "Starting")
                }
                Label { text: studio.microphoneState; color: window.dim }
                Item { Layout.fillWidth: true }
                ActionButton {
                    compact: true
                    text: studio.tone ? "Mute test tone" : "Enable test tone"
                    onClicked: studio.setTone(!studio.tone)
                }
            }
        }
    }
    Dialog {
        id: backupAudioDialog
        anchors.centerIn: parent
        width: 440
        title: "Recorder B audio"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: {
            studio.auxiliaryClip = backupClip.checked
            studio.auxiliaryMic = backupMic.checked
            backupRecordDialog.open()
        }
        onOpened: {
            backupClip.checked = studio.auxiliaryClip
            backupMic.checked = studio.auxiliaryMic
        }
        contentItem: ColumnLayout {
            ComboBox {
                id: backupAudio
                Layout.fillWidth: true
                model: ["Program mix", "Aux 1"]
                Accessible.name: "Recorder B audio bus"
            }
            Label {
                Layout.fillWidth: true
                visible: backupAudio.currentIndex === 1
                text: "Aux 1 is independent of cuts and the Program fader."
                wrapMode: Text.Wrap
            }
            CheckBox {
                id: backupClip
                visible: backupAudio.currentIndex === 1
                text: "Send clip to Aux 1"
            }
            CheckBox {
                id: backupMic
                visible: backupAudio.currentIndex === 1
                text: "Send enabled microphone to Aux 1"
            }
        }
    }
    FileDialog {
        id: backupRecordDialog
        title: "Save secondary Program recording"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "mkv"
        nameFilters: ["Matroska video (*.mkv)"]
        onAccepted: studio.recordBackupTo(selectedFile, backupAudio.currentIndex === 1)
    }
    Dialog {
        id: isoSourceDialog
        anchors.centerIn: parent
        width: 400
        title: "Record an isolated video"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: isoFileDialog.open()
        ColumnLayout {
            anchors.fill: parent
            Label { text: "Choose the source to record without audio." }
            ComboBox {
                id: isoSource
                Layout.fillWidth: true
                model: ["Clip", "Camera A", "Camera B"]
                Accessible.name: "ISO source"
            }
        }
    }
    FileDialog {
        id: isoFileDialog
        title: "Save the isolated recording"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "mkv"
        nameFilters: ["Matroska video (*.mkv)"]
        onAccepted: studio.recordIsoTo(selectedFile, 2 + isoSource.currentIndex)
    }
    Dialog {
        id: streamDialog
        anchors.centerIn: parent
        width: 420
        title: "Streaming destination"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: { studio.streamTo(destination.text.trim(), autoReconnect.checked); destination.clear() }
        onRejected: destination.clear()
        contentItem: ColumnLayout {
            TextField {
                id: destination
                Layout.fillWidth: true
                placeholderText: "RTMP or RTMPS URL"
                echoMode: TextInput.Password
                Accessible.name: "Destination URL and stream key"
            }
            CheckBox {
                id: autoReconnect
                text: "Reconnect automatically"
                checked: true
            }
        }
    }
    Dialog {
        id: camerasDialog
        anchors.centerIn: parent
        width: 475
        title: "Camera assignments"
        standardButtons: Dialog.Close
        readonly property var camera: studio.cameraInputs[Math.max(0, cameraSlot.currentIndex)]
        contentItem: ColumnLayout {
            spacing: 8
            ComboBox {
                id: cameraSlot
                Layout.fillWidth: true
                model: ["Camera A", "Camera B"]
                Accessible.name: "Camera slot"
            }
            Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: camerasDialog.camera.name ?
                    camerasDialog.camera.name + " · " + camerasDialog.camera.state : camerasDialog.camera.state
                color: window.dim
            }
            ComboBox {
                id: deviceList
                Layout.fillWidth: true
                enabled: count > 0
                displayText: count ? currentText : "No camera detected"
                Accessible.name: "Camera device"
            }
            RowLayout {
                ActionButton {
                    compact: true
                    text: "Refresh"
                    onClicked: deviceList.model = studio.cameras()
                }
                ActionButton {
                    compact: true
                    text: "Disconnect"
                    enabled: camerasDialog.camera.name.length > 0
                    onClicked: studio.clearCamera(cameraSlot.currentIndex)
                }
                Item { Layout.fillWidth: true }
                ActionButton {
                    compact: true
                    text: "Assign to Preview"
                    accent: true
                    enabled: deviceList.currentIndex >= 0
                    onClicked: {
                        if (studio.loadCamera(deviceList.currentIndex, cameraSlot.currentIndex)) {
                            studio.select(3 + cameraSlot.currentIndex)
                            camerasDialog.close()
                        }
                    }
                }
            }
        }
    }
    Dialog {
        id: exitDialog
        anchors.centerIn: parent
        width: 380
        title: "End the production?"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: {
            window.closing = true
            studio.stopStreaming()
            studio.stopRecording()
            studio.stopBackupRecording()
            studio.stopIso()
            if (!window.programRecording && !window.backupRecording && !window.isoRecording)
                window.close()
        }
        Label { text: "LiveForge will stop streaming and finalize the recording."; wrapMode: Text.Wrap }
    }
}
