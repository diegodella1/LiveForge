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
    readonly property var switcherSources: sceneInputs.map((name, slot) => ({
            name, slot,
            state: slot === 2 ? studio.sourceState :
                   slot === 3 || slot === 4 ? studio.cameraInputs[slot - 3].state : ""
        }))
        .concat(studio.sceneCatalog, studio.mediaInputs.filter(input => input.loaded))
    function openCameras(slot: int) {
        cameraSlot.currentIndex = slot
        deviceList.model = studio.cameras()
        cameraSoundList.model = studio.cameraAudioDevices()
        camerasDialog.selectCurrentAudio()
        camerasDialog.open()
    }
    property bool showLibrary: false
    onShowLibraryChanged: if (showLibrary) sceneInspector.close()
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
    readonly property bool canTake: !studio.playlistRunning && !studio.transitioning
                                    && studio.preview !== studio.program
    readonly property int previewSceneIndex: studio.sceneCatalog.findIndex(scene => scene.slot === studio.preview)

    function openSceneInspector(index: int) {
        studio.editScene(index)
        showLibrary = false
        sceneInspector.open()
    }

    function inputActions(slot: int): var {
        const row = studio.sceneCatalog.findIndex(scene => scene.slot === slot)
        if (row >= 0) {
            const scene = studio.sceneCatalog[row]
            const canEdit = studio.canEditScene(slot)
            return [
                { label: "Edit scene…", enabled: canEdit, run: () => window.openSceneInspector(scene.index) },
                { label: "Rename scene…", enabled: true, run: () => {
                    sceneNameDialog.slot = slot
                    sceneName.text = scene.name
                    sceneNameDialog.open()
                }},
                { label: "Duplicate scene", enabled: studio.sceneCatalog.length < studio.sceneLimit,
                  run: () => studio.createScene(slot) },
                { label: "Move left", enabled: row > 0, run: () => studio.moveScene(slot, -1) },
                { label: "Move right", enabled: row + 1 < studio.sceneCatalog.length,
                  run: () => studio.moveScene(slot, 1) },
                { label: "Remove scene…", enabled: canEdit && studio.sceneCatalog.length > 1, run: () => {
                    removeSceneDialog.slot = slot
                    removeSceneDialog.open()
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
        if (input.screen) {
            const sharing = input.available || input.state === "Selecting screen"
            return [{ label: sharing ? "Stop sharing" : "Choose screen or window…",
                      enabled: sharing || studio.screenCaptureAvailable,
                      run: () => sharing ? studio.stopScreenInput(slot) : studio.shareScreenInput(slot) }]
        }
        const actions = [
            { label: "Change source…", enabled: !input.replacing, run: () => window.openSourceEditor(input.id) },
            { label: "Manage in library…", enabled: true, run: () => {
                window.chooseMedia(slot)
                window.showLibrary = true
            }}
        ]
        if (!input.image && !input.web && !input.network) {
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
        inputMenu.popup(anchor, Math.min(0, anchor.width - inputMenu.width), -inputMenu.implicitHeight - 6)
    }

    function openSourceEditor(id: string) {
        changeSourceDialog.inputId = id
        changeSourceDialog.open()
    }

    readonly property var layerSources: sceneInputs.map((name, slot) => ({ name, slot }))
        .concat(studio.mediaInputs.filter(input => input.loaded), studio.nestedSceneSources)
    function inputLabel(slot: int): string {
        if (slot >= 0 && slot < sceneInputs.length)
            return sceneInputs[slot]
        const item = studio.sceneCatalog.concat(studio.mediaInputs).find(input => input.slot === slot)
        return item ? item.name : "Unavailable"
    }
    property bool closing: false
    property string outputDisplayName: ""
    readonly property var displays: Qt.application.screens
    readonly property var displayNames: Array.from(displays, display => display.name)
    readonly property bool programRecording: studio.recordState !== "Idle" && studio.recordState !== "Error"
    readonly property bool backupRecording: studio.backupRecordState !== "Idle" && studio.backupRecordState !== "Error"
    readonly property bool isoRecording: studio.isolatedRecordings.length > 0
    readonly property bool srtSending: studio.srtState === "Starting" || studio.srtState === "Sending"
    readonly property var outputStates: [
        { name: "REC A", state: studio.recordState },
        { name: "REC B", state: studio.backupRecordState },
        { name: "ISO", state: studio.isoState },
        { name: "RTMP", state: studio.streamState },
        { name: "SRT", state: studio.srtState }
    ]

    onClosing: function(close) {
        if (!closing && (programRecording || backupRecording || isoRecording || studio.streaming || srtSending)) {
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

    function replaceProject(action) {
        if (studio.projectHasChanges()) {
            replaceProjectDialog.action = action
            replaceProjectDialog.open()
        } else {
            action()
        }
    }

    Component.onCompleted: {
        if (studio.recoveryAvailable)
            recoveryDialog.open()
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
        function onDesktopTargetRequested(inputId, targets) {
            desktopPicker.inputId = inputId
            desktopTarget.model = targets
            desktopTarget.currentIndex = -1
            desktopPicker.open()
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

    component SceneInspector: Pane {
        id: inspector
        required property string title
        default property alias fields: fieldLayout.data
        property bool cropping: false
        property bool colorMode: false
        property bool chromaMode: false
        property bool cropAvailable: false
        Layout.preferredWidth: Math.min(425, window.width * 0.36)
        Layout.fillHeight: true
        visible: false
        padding: 10

        function open() { visible = true }
        function close() {
            studio.endSceneEdit()
            visible = false
        }

        background: Rectangle {
            radius: 12
            color: window.surface
            border.color: window.edge
        }
        contentItem: ColumnLayout {
            spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: inspector.title
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                ActionButton {
                    objectName: "liveforgeCropMode"
                    compact: true
                    text: inspector.cropping ? "Position" : "Crop and rotate"
                    enabled: inspector.cropAvailable && studio.sceneEditable
                             && studio.preview === studio.sceneEditorSlot
                    onClicked: {
                        studio.endSceneEdit()
                        inspector.colorMode = false
                        inspector.chromaMode = false
                        inspector.cropping = !inspector.cropping
                    }
                }
                ActionButton {
                    compact: true
                    text: "Close"
                    onClicked: inspector.close()
                }
            }
            Label {
                Layout.fillWidth: true
                visible: !studio.sceneEditable || studio.preview !== studio.sceneEditorSlot
                text: !studio.sceneEditable ? "Scene editing is locked while on air or in transition."
                      : "Select this scene in Preview to edit it."
                wrapMode: Text.Wrap
                color: window.dim
            }
            RowLayout {
                enabled: studio.sceneEditable && studio.preview === studio.sceneEditorSlot
                ActionButton {
                    compact: true
                    text: "Undo"
                    enabled: studio.sceneCanUndo
                    onClicked: studio.undoSceneEdit()
                }
                ActionButton {
                    compact: true
                    text: "Redo"
                    enabled: studio.sceneCanRedo
                    onClicked: studio.redoSceneEdit()
                }
                ActionButton {
                    objectName: "liveforgeLayerColorMode"
                    compact: true
                    text: "Color"
                    Accessible.name: "Adjust layer color"
                    accent: inspector.colorMode
                    enabled: inspector.cropAvailable || inspector.colorMode
                    onClicked: {
                        studio.endSceneEdit()
                        inspector.cropping = false
                        inspector.chromaMode = false
                        inspector.colorMode = !inspector.colorMode
                    }
                }
                ActionButton {
                    objectName: "liveforgeLayerChromaMode"
                    compact: true
                    text: "Chroma"
                    Accessible.name: "Adjust layer chroma key"
                    accent: inspector.chromaMode
                    enabled: inspector.cropAvailable || inspector.chromaMode
                    onClicked: {
                        studio.endSceneEdit()
                        inspector.cropping = false
                        inspector.colorMode = false
                        inspector.chromaMode = !inspector.chromaMode
                    }
                }
            }
            ScrollView {
                id: inspectorScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: contentHeight > availableHeight
                                           ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                ColumnLayout {
                    id: fieldLayout
                    width: inspectorScroll.availableWidth
                    enabled: studio.sceneEditable
                }
            }
        }
    }

    component LayerTab: TabButton {
        id: tab
        implicitHeight: 32
        contentItem: Label {
            text: tab.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: tab.checked ? window.green : window.dim
            font.weight: tab.checked ? Font.DemiBold : Font.Normal
        }
        background: Rectangle {
            radius: 5
            color: tab.checked ? "#243b2e" : tab.hovered ? "#303b32" : window.surface
            border.color: tab.activeFocus ? window.green : window.edge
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
        implicitHeight: 68
        padding: 9
        Accessible.name: [sourceName.text, sourceStatus.text, sourceHealth.text].filter(text => text).join(", ")
        onClicked: {
            if (!canPreview)
                return
            if (input.isScene)
                studio.editScene(input.index)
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
                textFormat: Text.PlainText
                color: tile.canPreview ? window.ink : window.dim
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Label {
                id: sourceStatus
                width: parent.width
                text: tile.onProgram && tile.inPreview ? "Program + Preview" :
                      tile.onProgram ? "Program" : tile.inPreview ? "Preview" : ""
                visible: text.length > 0
                color: tile.onProgram ? window.red : tile.inPreview ? window.green : window.dim
                font.pixelSize: 11
                elide: Text.ElideRight
            }
            Label {
                id: sourceHealth
                width: parent.width
                text: tile.input.replacing ? "Preparing replacement" : tile.input.state || ""
                visible: text.length > 0
                color: /missing|error|unavailable|reconnecting/i.test(text) ? window.red : window.dim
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
                Layout.preferredHeight: 34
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
                    textFormat: Text.PlainText
                    color: window.ink
                    font.weight: Font.DemiBold
                    font.pixelSize: 16
                }
                ActionButton {
                    compact: true
                    visible: !card.program && window.previewSceneIndex >= 0 && !sceneInspector.visible
                    enabled: visible && !studio.transitioning && studio.canEditScene(studio.preview)
                    text: "Edit scene"
                    onClicked: window.openSceneInspector(studio.sceneCatalog[window.previewSceneIndex].index)
                }
            }
            VideoMonitor {
                Layout.fillHeight: true
                Layout.fillWidth: true
                program: card.program
                Loader {
                    anchors.fill: parent
                    active: !card.program && sceneInspector.visible && studio.sceneEditable
                            && studio.preview === studio.sceneEditorSlot
                    sourceComponent: Item {
                        Item {
                            anchors.centerIn: parent
                            width: Math.min(parent.width, parent.height * 16 / 9)
                            height: width * 9 / 16
                            enabled: studio.sceneEditable
                            Rectangle {
                                anchors.centerIn: parent
                                width: parent.width * 0.9
                                height: parent.height * 0.9
                                color: "transparent"
                                border.color: "#aaffffff"
                                visible: sceneInspector.selectedLayer > 0
                            }
                            Repeater {
                                model: 4
                                delegate: LayerOutline {
                                    required property int index
                                    readonly property int layerNumber: index
                                    readonly property var settings: sceneInspector.layerSettings[layerNumber]
                                    objectName: "liveforgePreviewLayer" + layerNumber
                                    anchors.fill: parent
                                    selected: sceneInspector.selectedLayer === layerNumber
                                    enabled: parent.enabled && visible
                                    visible: settings.source >= 0 && settings.visible
                                             && (layerNumber > 0 || (selected && sceneInspector.cropping))
                                    cropping: sceneInspector.cropping
                                    transformSettings: studio.layerTransforms[layerNumber]
                                    sizePercent: settings.size
                                    maximumSize: layerNumber === 1 ? 65 : 100
                                    horizontal: settings.x
                                    vertical: settings.y
                                    onChosen: sceneInspector.selectedLayer = layerNumber
                                    onEditingChanged: active => {
                                        if (active)
                                            studio.beginSceneEdit()
                                        else
                                            studio.endSceneEdit()
                                    }
                                    onTransformed: (size, x, y) => sceneInspector.updateLayer(layerNumber, {size, x, y})
                                    onCropped: (edge, value) => sceneInspector.updateTransform(layerNumber, {[edge]: value})
                                }
                            }
                        }
                    }
                }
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
                        onTriggered: window.replaceProject(() => studio.openPreviousProject())
                    }
                    InputChoice {
                        text: "Recover unsaved project…"
                        visible: studio.recoveryAvailable
                        onTriggered: recoveryDialog.open()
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
                    InputChoice {
                        readonly property int activeReturns: studio.guestReturns.filter(route => route.active).length
                        text: activeReturns ? "Guest returns · " + activeReturns : "Guest returns…"
                        onTriggered: guestReturnsDialog.open()
                    }
                    InputChoice { text: "Transition settings…"; onTriggered: transitionDialog.open() }
                    InputChoice { text: "Keyboard shortcuts…"; onTriggered: keyboardDialog.open() }
                    InputChoice { text: "System check…"; onTriggered: systemCheckDialog.open() }
                }
            }
        }

        RowLayout {
            id: monitorRow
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
                enabled: window.canTake
                onClicked: studio.take()
                ToolTip.visible: hovered
                ToolTip.text: keyboardBindings.actions[0].display
                    ? "Cut to Preview · " + keyboardBindings.actions[0].display : "Cut to Preview"
            }
            ActionButton {
                text: "Fade"
                Accessible.description: studio.fadeMilliseconds + " milliseconds"
                enabled: window.canTake
                onClicked: studio.take(studio.fadeMilliseconds)
                ToolTip.visible: hovered
                ToolTip.text: studio.fadeMilliseconds + " ms"
                    + (keyboardBindings.actions[1].display ? " · " + keyboardBindings.actions[1].display : "")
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
                text: studio.monitorState === "Listening" || studio.monitorState === "Starting"
                      ? (studio.monitorAuxiliary ? "Audio · Aux 1" : studio.monitorAfterFader ? "Audio · AFL" : "Audio · PFL") :
                      studio.microphoneState === "Live" ? "Audio · Mic live" :
                      studio.microphoneState === "Starting" ? "Audio · Starting" : "Audio…"
                accent: studio.microphoneState === "Live"
                onClicked: micDialog.open()
            }
        }

        Pane {
            id: overlayDesk
            objectName: "liveforgeOverlayDesk"
            Layout.fillWidth: true
            visible: false
            padding: 10
            background: Rectangle {
                radius: 10
                color: window.surface
                border.color: window.edge
            }
            property int slot: 0
            readonly property var channel: studio.overlayChannels[slot]
            readonly property var inputs: [
                { name: "Clip", slot: 2 }, { name: "Camera A", slot: 3 }, { name: "Camera B", slot: 4 }
            ].concat(studio.mediaInputs)

            function loadChannel() {
                studio.clearOverlayPreview()
                overlayKind.currentIndex = channel.source < 0 ? 0 : 1
                overlayLayout.currentIndex = channel.layout
                overlayName.text = channel.headline
                overlayDetail.text = channel.detail
                overlaySource.currentIndex = inputs.findIndex(input => input.slot === channel.source)
            }

            function open() {
                sceneInspector.close()
                visible = true
                window.showLibrary = false
                loadChannel()
            }

            function prepare(): bool {
                return overlayKind.currentIndex === 0
                    ? studio.prepareTitle(slot, overlayLayout.currentIndex, overlayName.text, overlayDetail.text)
                    : studio.prepareOverlayInput(slot, overlaySource.currentValue, overlayLayout.currentIndex)
            }

            onVisibleChanged: if (!visible) studio.clearOverlayPreview()

            contentItem: ColumnLayout {
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: "Overlays"
                        Layout.rightMargin: 8
                        font.weight: Font.DemiBold
                    }
                    Repeater {
                        model: studio.overlayChannels.length
                        delegate: ActionButton {
                            required property int index
                            readonly property var channel: studio.overlayChannels[index]
                            Layout.preferredWidth: 34
                            compact: true
                            text: index + 1
                            live: channel.live
                            accent: overlayDesk.slot === index
                            Accessible.name: "Overlay " + (index + 1)
                                + (channel.name ? " " + channel.name : "") + (live ? ", on air" : "")
                            ToolTip.visible: hovered && channel.ready
                            ToolTip.text: channel.live ? channel.liveName : channel.name
                            onClicked: {
                                if (overlayDesk.slot !== index) {
                                    overlayDesk.slot = index
                                    overlayDesk.loadChannel()
                                }
                            }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        elide: Text.ElideRight
                        color: overlayDesk.channel.live ? window.red : window.dim
                        text: overlayDesk.channel.pending ? "Waiting for picture…"
                            : overlayDesk.channel.live ? "On air · " + overlayDesk.channel.liveName
                            : overlayDesk.channel.ready ? "Ready · " + overlayDesk.channel.name : ""
                    }
                    ActionButton {
                        compact: true
                        text: "Close"
                        Accessible.name: "Close overlay controls"
                        onClicked: overlayDesk.visible = false
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    ComboBox {
                        id: overlayKind
                        Layout.preferredWidth: 95
                        Accessible.name: "Overlay type"
                        model: ["Title", "Input"]
                        onActivated: {
                            overlayLayout.currentIndex = 0
                            studio.clearOverlayPreview()
                        }
                    }
                    ComboBox {
                        id: overlayLayout
                        Layout.preferredWidth: 134
                        Accessible.name: "Overlay layout"
                        model: overlayKind.currentIndex === 0
                            ? ["Lower third", "Scoreboard", "Corner label"]
                            : ["Full frame", "Top right", "Bottom right"]
                    }
                    EditorField {
                        id: overlayName
                        Layout.fillWidth: true
                        placeholderText: "Title text"
                        Accessible.name: placeholderText
                        maximumLength: 80
                        visible: overlayKind.currentIndex === 0
                    }
                    EditorField {
                        id: overlayDetail
                        Layout.fillWidth: true
                        placeholderText: "Second line"
                        Accessible.name: placeholderText
                        maximumLength: 130
                        visible: overlayKind.currentIndex === 0
                    }
                    ComboBox {
                        id: overlaySource
                        Layout.fillWidth: true
                        model: overlayDesk.inputs
                        textRole: "name"
                        valueRole: "slot"
                        Accessible.name: "Overlay input"
                        displayText: currentIndex < 0 ? "Choose input" : currentText
                        visible: overlayKind.currentIndex === 1
                    }
                    ActionButton {
                        compact: true
                        text: "Preview"
                        enabled: overlayTake.canPrepare
                        onClicked: { if (overlayDesk.prepare()) studio.previewOverlay(overlayDesk.slot) }
                    }
                    ActionButton {
                        id: overlayTake
                        compact: true
                        readonly property bool canPrepare: overlayKind.currentIndex === 0
                            ? overlayName.text.trim().length > 0 : overlaySource.currentIndex >= 0
                        text: overlayDesk.channel.live ? "Apply on air" : "Take"
                        accent: true
                        enabled: canPrepare && !overlayDesk.channel.pending
                        onClicked: { if (overlayDesk.prepare()) studio.takeOverlayChannel(overlayDesk.slot) }
                    }
                    ActionButton {
                        compact: true
                        text: overlayDesk.channel.live ? "Remove from air" : "Cancel take"
                        visible: overlayDesk.channel.live || overlayDesk.channel.pending
                        onClicked: studio.hideOverlayChannel(overlayDesk.slot)
                    }
                    ActionButton {
                        compact: true
                        text: "Clear channel"
                        visible: overlayDesk.channel.ready && !overlayDesk.channel.live && !overlayDesk.channel.pending
                        onClicked: {
                            studio.clearOverlayChannel(overlayDesk.slot)
                            overlayDesk.loadChannel()
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 132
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
                    currentIndex: window.switcherSources.findIndex(input => input.slot === studio.preview)
                    keyNavigationEnabled: false
                    onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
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
                            text: window.selectedMedia && window.selectedMedia.screen ? window.selectedMedia.state :
                                  window.selectedMedia ? (window.selectedMedia.network ? window.selectedMedia.state :
                                  window.selectedMedia.web ? "Browser" :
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
                                text: window.selectedMedia && window.selectedMedia.screen && !window.selectedMedia.available
                                      ? "Choose screen…" :
                                      window.selectedMedia && window.selectedMedia.loaded ? "Send to Preview" : "Load to Preview"
                                accent: true
                                enabled: window.selectedMedia !== null && (window.selectedMedia.screen && !window.selectedMedia.available
                                         ? studio.screenCaptureAvailable && window.selectedMedia.state !== "Selecting screen" :
                                         window.selectedMedia.loaded ?
                                         window.selectedMedia.available : window.selectedMedia.state !== "Missing" && window.loadedMediaCount < 4)
                                onClicked: {
                                    const slot = window.selectedMedia.slot
                                    if (window.selectedMedia.screen && !window.selectedMedia.available)
                                        studio.shareScreenInput(slot)
                                    else if (studio.setMediaInputLoaded(slot, true) && window.selectedMedia.available)
                                        studio.select(slot)
                                }
                            }
                            ActionButton {
                                compact: true
                                text: window.selectedMedia && window.selectedMedia.state === "Playing" ? "Pause" : "Play"
                                visible: window.selectedMedia !== null && window.selectedMedia.loaded &&
                                         !window.selectedMedia.image && !window.selectedMedia.web &&
                                         !window.selectedMedia.screen && !window.selectedMedia.network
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
                                        enabled: window.selectedMedia !== null && !window.selectedMedia.screen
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
                        text: "Scene"
                        enabled: studio.sceneCatalog.length < studio.sceneLimit
                        onTriggered: studio.createScene(-1)
                    }
                    InputChoice {
                        text: "Camera…"
                        onTriggered: window.openCameras(studio.preview === 4 ? 1 : 0)
                    }
                    InputChoice {
                        text: "Screen or window…"
                        visible: Qt.platform.os === "linux" || Qt.platform.os === "windows"
                        enabled: studio.screenCaptureAvailable
                        onTriggered: screenShareDialog.open()
                    }
                    InputChoice {
                        text: "Video files…"
                        onTriggered: { inputBankFiles.kind = "Video"; inputBankFiles.open() }
                    }
                    InputChoice {
                        text: "Images…"
                        onTriggered: { inputBankFiles.kind = "Image"; inputBankFiles.open() }
                    }
                    InputChoice {
                        text: "Network stream…"
                        onTriggered: {
                            networkAddressDialog.inputId = ""
                            networkAddress.text = ""
                            networkAddressDialog.open()
                        }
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
                onClicked: {
                    window.showLibrary = !window.showLibrary
                    if (window.showLibrary)
                        overlayDesk.visible = false
                }
            }
            Item { Layout.fillWidth: true }
            ActionButton {
                compact: true
                objectName: "liveforgeGraphicsButton"
                readonly property int liveCount: studio.overlayChannels.filter(channel => channel.live).length
                    + (studio.overlayState === "Graphic on air" ? 1 : 0)
                text: liveCount ? "Graphics · " + liveCount + " live" : "Graphics"
                live: liveCount > 0
                onClicked: graphicsMenu.open()
                DeskMenu {
                    id: graphicsMenu
                    objectName: "liveforgeGraphicsMenu"
                    y: -height - 6
                    InputChoice { text: "Overlay channels…"; onTriggered: overlayDesk.open() }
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
                    window.programRecording ? "A" : "", window.backupRecording ? "B" : "",
                    window.isoRecording ? "ISO " + studio.isolatedRecordings.length : ""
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
                        onTriggered: window.programRecording ? studio.stopRecording() : programRecordOptions.open()
                    }
                    InputChoice {
                        text: studio.backupRecordState === "Finalizing" ? "Finalizing recorder B" :
                              window.backupRecording ? "Stop recorder B" : "Record backup…"
                        enabled: studio.backupRecordState !== "Finalizing"
                        onTriggered: window.backupRecording ? studio.stopBackupRecording() : backupAudioDialog.open()
                    }
                    InputChoice {
                        text: "Isolated recordings…"
                        onTriggered: isoSourceDialog.open()
                    }
                    InputChoice { text: "Check storage…"; onTriggered: recordingStorageDialog.open() }
                }
            }
            ActionButton {
                compact: true
                text: window.srtSending && studio.streaming ? "Stream · 2" : "Stream…"
                live: studio.streaming || window.srtSending
                onClicked: streamMenu.open()
                DeskMenu {
                    id: streamMenu
                    y: -height - 6
                    InputChoice {
                        text: !studio.streaming ? "Start RTMP…" : studio.streamRetryCount > 0
                              && studio.streamState !== "Sending" ? "Cancel RTMP retry" : "Stop RTMP"
                        onTriggered: studio.streaming ? studio.stopStreaming() : streamDialog.open()
                    }
                    InputChoice {
                        text: window.srtSending ? "Stop SRT" : "Start SRT…"
                        enabled: studio.srtAvailable
                        onTriggered: window.srtSending ? studio.stopSrt() : srtDialog.open()
                    }
                }
            }
        }
        RowLayout {
            objectName: "liveforgeOutputStatus"
            Layout.fillWidth: true
            spacing: 14
            Repeater {
                model: window.outputStates
                delegate: Label {
                    required property var modelData
                    text: modelData.name + " · " + modelData.state
                    color: modelData.state === "Error" ? window.red :
                           modelData.state === "Recording" || modelData.state === "Sending" ? window.green : window.dim
                    font.pixelSize: 12
                }
            }
            Item { Layout.fillWidth: true }
            ActionButton {
                compact: true
                visible: studio.rundownArmed
                text: !studio.rundownSaved ? "Schedule · Unsaved" : studio.rundownHeld ? "Schedule · Held" : "Schedule · Armed"
                onClicked: rundownDialog.open()
                ToolTip.visible: hovered
                ToolTip.text: studio.rundownStatus
            }
        }
        Label {
            Layout.fillWidth: true
            visible: studio.notice.length > 0
            text: studio.notice
            color: window.ink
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
    Repeater {
        model: keyboardBindings.actions
        delegate: Item {
            required property var modelData
            Shortcut {
                sequence: modelData.sequence
                autoRepeat: false
                enabled: !keyboardDialog.visible && modelData.sequence !== "" && canRun()
                function canRun(): bool {
                    switch (modelData.id) {
                    case "cut":
                    case "fade": return window.canTake
                    case "blackout": return true
                    case "nextClip": return studio.playlistRunning && studio.nextPlaylistIndex >= 0
                        && studio.nextPlaylistIndex !== studio.playlistIndex
                    case "holdSchedule": return studio.rundownArmed
                    }
                    return false
                }
                onActivated: {
                    switch (modelData.id) {
                    case "cut": studio.take(); break
                    case "fade": studio.take(studio.fadeMilliseconds); break
                    case "blackout": studio.toggleBlackout(); break
                    case "nextClip": studio.nextPlaylistClip(); break
                    case "holdSchedule": studio.rundownHeld = !studio.rundownHeld; break
                    }
                }
            }
        }
    }
    Dialog {
        id: keyboardDialog
        objectName: "liveforgeKeyboardShortcuts"
        anchors.centerIn: parent
        width: Math.min(640, window.width - 48)
        title: "Keyboard shortcuts"
        modal: true
        standardButtons: Dialog.Close
        property int learning: -1
        property string issue: ""
        onClosed: {
            learning = -1
            issue = ""
        }
        contentItem: ColumnLayout {
            spacing: 8
            Repeater {
                model: keyboardBindings.actions
                delegate: RowLayout {
                    required property int index
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 8
                    Label { text: modelData.name; Layout.fillWidth: true }
                    Label {
                        text: modelData.display || "Unassigned"
                        Layout.preferredWidth: 156
                        elide: Text.ElideRight
                    }
                    ActionButton {
                        text: keyboardDialog.learning === index ? "Listening…" : "Assign…"
                        objectName: "liveforgeKeyboardAssign-" + modelData.id
                        Accessible.name: "Assign shortcut for " + modelData.name
                        onClicked: {
                            keyboardDialog.learning = index
                            keyboardDialog.issue = ""
                            shortcutCapture.forceActiveFocus()
                        }
                    }
                    ActionButton {
                        text: "Clear"
                        Accessible.name: "Clear shortcut for " + modelData.name
                        enabled: modelData.sequence !== ""
                        onClicked: {
                            keyboardDialog.learning = -1
                            keyboardDialog.issue = keyboardBindings.clear(index)
                        }
                    }
                }
            }
            Item {
                id: shortcutCapture
                Keys.onShortcutOverride: event => event.accepted = keyboardDialog.learning >= 0
                Keys.onPressed: event => {
                    if (keyboardDialog.learning < 0)
                        return
                    event.accepted = true
                    if (event.key === Qt.Key_Escape) {
                        keyboardDialog.learning = -1
                        keyboardDialog.issue = ""
                    } else if (!event.isAutoRepeat && ![Qt.Key_Control, Qt.Key_Alt, Qt.Key_Shift, Qt.Key_Meta].includes(event.key)) {
                        keyboardDialog.issue = keyboardBindings.assign(keyboardDialog.learning, event.key, event.modifiers)
                        if (!keyboardDialog.issue)
                            keyboardDialog.learning = -1
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: keyboardDialog.issue || (keyboardDialog.learning >= 0
                        ? "Press a key combination. Esc cancels." : "Active while the production desk has focus.")
                    color: keyboardDialog.issue ? window.red : window.dim
                    wrapMode: Text.Wrap
                }
                ActionButton {
                    text: "Restore defaults"
                    onClicked: {
                        keyboardDialog.learning = -1
                        keyboardDialog.issue = keyboardBindings.restoreDefaults()
                    }
                }
            }
        }
    }
    FileDialog {
        id: openProjectDialog
        title: "Open a LiveForge project"
        nameFilters: ["LiveForge project (*.lfproject)"]
        onAccepted: {
            const url = selectedFile
            window.replaceProject(() => studio.openProject(url))
        }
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
                model: []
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
            RowLayout {
                ActionButton { text: "Check again"; onClicked: mediaCheck.model = studio.checkMediaFiles() }
                ActionButton {
                    text: "Relink from folder…"
                    enabled: mediaCheck.model.some(item => !item.ready)
                    onClicked: relinkFolder.open()
                }
            }
        }
    }
    FolderDialog {
        id: relinkFolder
        title: "Locate missing project media"
        onAccepted: {
            studio.relinkMissingFiles(selectedFolder)
            mediaCheck.model = studio.checkMediaFiles()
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
            ActionButton {
                Layout.fillWidth: true
                text: "Network stream…"
                onClicked: {
                    const entry = changeSourceDialog.input
                    networkAddressDialog.inputId = changeSourceDialog.inputId
                    networkAddress.text = entry && entry.network ? entry.path : ""
                    changeSourceDialog.close()
                    networkAddressDialog.open()
                }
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
        id: networkAddressDialog
        anchors.centerIn: parent
        width: 460
        title: inputId ? "Change network stream" : "Add network stream"
        property string inputId: ""
        onOpened: networkAddress.forceActiveFocus()
        footer: DialogButtonBox {
            ActionButton {
                text: "Cancel"
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            ActionButton {
                text: networkAddressDialog.inputId ? "Change source" : "Add stream"
                accent: true
                enabled: studio.acceptsNetworkAddress(networkAddress.text.trim())
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: {
            const address = networkAddress.text.trim()
            if (inputId) {
                studio.changeMediaSource(inputId, address)
            } else {
                const added = studio.addMediaInput(address, false)
                if (added < 0)
                    return
                window.showLibrary = true
                mediaSearch.clear()
                window.chooseMedia(added)
                if (window.loadedMediaCount < 4)
                    studio.setMediaInputLoaded(added, true)
            }
        }
        contentItem: ColumnLayout {
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: window.dim
                text: "Use an RTSP address or an SRT caller address without credentials."
            }
            EditorField {
                id: networkAddress
                Layout.fillWidth: true
                placeholderText: "rtsp://host/path or srt://host:port"
                Accessible.name: "Network stream address"
            }
        }
    }
    component LayerOutline: Item {
        id: canvas
        required property int sizePercent
        required property int maximumSize
        required property int horizontal
        required property int vertical
        signal transformed(int size, int horizontal, int vertical)
        required property bool selected
        required property bool cropping
        required property var transformSettings
        signal editingChanged(bool active)
        signal cropped(string edge, int value)
        signal chosen()
        clip: true

        Rectangle {
            id: outline
            width: canvas.width * canvas.sizePercent / 100
            height: canvas.height * canvas.sizePercent / 100
            x: drag.active ? Math.max(0, Math.min(canvas.width - width, drag.startX + drag.translation.x))
                           : (canvas.width - width) * canvas.horizontal / 100
            y: drag.active ? Math.max(0, Math.min(canvas.height - height, drag.startY + drag.translation.y))
                           : (canvas.height - height) * canvas.vertical / 100
            color: "transparent"
            border.color: canvas.selected ? window.green : "#aaffffff"
            border.width: canvas.selected ? 2 : 1
            activeFocusOnTab: canvas.selected
            Accessible.role: Accessible.Pane
            Accessible.name: "Selected layer on Preview"
            Accessible.description: "Use the arrow keys to move the layer. Use plus or minus to resize."
            Keys.onPressed: event => {
                if (event.matches(StandardKey.Undo) || event.matches(StandardKey.Redo)) {
                    event.accepted = true
                    if (event.matches(StandardKey.Undo))
                        studio.undoSceneEdit()
                    else
                        studio.redoSceneEdit()
                    return
                }
                if (canvas.cropping)
                    return
                let x = canvas.horizontal
                let y = canvas.vertical
                let size = canvas.sizePercent
                const step = event.modifiers & Qt.ShiftModifier ? 5 : 1
                switch (event.key) {
                case Qt.Key_Left: x -= step; break
                case Qt.Key_Right: x += step; break
                case Qt.Key_Up: y -= step; break
                case Qt.Key_Down: y += step; break
                case Qt.Key_Plus:
                case Qt.Key_Equal: size += step; break
                case Qt.Key_Minus: size -= step; break
                default: return
                }
                event.accepted = true
                canvas.transformed(Math.max(10, Math.min(canvas.maximumSize, size)),
                                   Math.max(0, Math.min(100, x)), Math.max(0, Math.min(100, y)))
            }
            TapHandler {
                onTapped: {
                    canvas.chosen()
                    outline.forceActiveFocus()
                }
            }
            DragHandler {
                id: drag
                enabled: canvas.selected && !canvas.cropping && !resize.active
                target: null
                property real startX
                property real startY
                onActiveChanged: {
                    canvas.editingChanged(active)
                    if (active) {
                        outline.forceActiveFocus()
                        startX = (canvas.width - outline.width) * canvas.horizontal / 100
                        startY = (canvas.height - outline.height) * canvas.vertical / 100
                    }
                }
                onTranslationChanged: {
                    if (!active)
                        return
                    const availableX = canvas.width - outline.width
                    const availableY = canvas.height - outline.height
                    const horizontal = availableX > 0 ? Math.round(100 * outline.x / availableX) : canvas.horizontal
                    const vertical = availableY > 0 ? Math.round(100 * outline.y / availableY) : canvas.vertical
                    if (horizontal !== canvas.horizontal || vertical !== canvas.vertical)
                        canvas.transformed(canvas.sizePercent, horizontal, vertical)
                }
            }
            Rectangle {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                width: Math.min(14, parent.width / 2)
                height: width
                visible: canvas.selected && !canvas.cropping
                color: window.green
                DragHandler {
                    id: resize
                    target: null
                    property int startSize
                    property real startX
                    property real startY
                    onActiveChanged: {
                        canvas.editingChanged(active)
                        if (active) {
                            outline.forceActiveFocus()
                            startSize = canvas.sizePercent
                            startX = outline.x
                            startY = outline.y
                        }
                    }
                    onTranslationChanged: {
                        if (!active)
                            return
                        const size = Math.round(startSize + 100 * translation.x / canvas.width)
                        const boundedSize = Math.max(10, Math.min(canvas.maximumSize, size))
                        if (boundedSize !== canvas.sizePercent) {
                            const availableX = canvas.width * (1 - boundedSize / 100)
                            const availableY = canvas.height * (1 - boundedSize / 100)
                            const horizontal = availableX > 0 ? Math.round(100 * Math.min(1, startX / availableX))
                                                              : canvas.horizontal
                            const vertical = availableY > 0 ? Math.round(100 * Math.min(1, startY / availableY))
                                                            : canvas.vertical
                            canvas.transformed(boundedSize, horizontal, vertical)
                        }
                    }
                }
            }
            Repeater {
                model: canvas.selected && canvas.cropping ? 4 : 0
                delegate: Rectangle {
                    id: handle
                    required property int index
                    readonly property bool horizontal: index % 2 === 0
                    readonly property string edge: ["left", "top", "right", "bottom"]
                        [(index + 4 - canvas.transformSettings.rotation) % 4]
                    x: index === 0 ? 0 : index === 2 ? outline.width - width : (outline.width - width) / 2
                    y: index === 1 ? 0 : index === 3 ? outline.height - height : (outline.height - height) / 2
                    width: horizontal ? 8 : Math.min(24, outline.width / 2)
                    height: horizontal ? Math.min(24, outline.height / 2) : 8
                    radius: 2
                    color: window.green
                    DragHandler {
                        target: null
                        xAxis.enabled: handle.horizontal
                        yAxis.enabled: !handle.horizontal
                        property int initialCrop
                        onActiveChanged: {
                            canvas.editingChanged(active)
                            if (active)
                                initialCrop = canvas.transformSettings[handle.edge]
                        }
                        onTranslationChanged: {
                            if (!active)
                                return
                            const distance = handle.horizontal ? translation.x : translation.y
                            const span = handle.horizontal ? outline.width : outline.height
                            const direction = handle.index < 2 ? 1 : -1
                            const next = Math.round(initialCrop + direction * 100 * distance / Math.max(1, span))
                            canvas.cropped(handle.edge, Math.max(0, Math.min(45, next)))
                        }
                    }
                }
            }
        }
    }

    SceneInspector {
        id: sceneInspector
        objectName: "liveforgeSceneInspector"
        parent: monitorRow
        title: window.inputLabel(studio.sceneEditorSlot)
        property int selectedLayer: 1
        cropAvailable: settings.source >= 0
        readonly property var layerSettings: [
            { source: studio.scene.background, size: 100, x: 0, y: 0, visible: true },
            { source: studio.scene.inset, size: studio.scene.size, x: studio.scene.horizontal,
              y: studio.scene.vertical, opacity: studio.scene.opacity, visible: true },
            ...studio.extraLayers
        ]
        readonly property var settings: layerSettings[selectedLayer]
        readonly property var sourceChoices: selectedLayer === 0 ? window.layerSources
                                            : [{ name: "None", slot: -1 }].concat(window.layerSources)
        readonly property bool canTransform: selectedLayer > 0 && settings.source >= 0
        readonly property var transformSettings: studio.layerTransforms[selectedLayer]
        readonly property var colorSettings: studio.layerColors[selectedLayer]
        readonly property var chromaSettings: studio.layerChroma[selectedLayer]
        readonly property bool chromaSourceSupported: !studio.mediaInputs.some(input =>
            input.slot === settings.source && (input.image || input.web))

        function updateTransform(index, changes) {
            if (!studio.sceneEditable || studio.preview !== studio.sceneEditorSlot)
                return
            const transform = Object.assign({}, studio.layerTransforms[index], changes)
            studio.transformLayer(index, transform.left, transform.top, transform.right, transform.bottom, transform.rotation)
        }

        function updateLayer(index, changes) {
            if (!studio.sceneEditable || studio.preview !== studio.sceneEditorSlot)
                return
            const layer = Object.assign({}, layerSettings[index], changes)
            if (index === 0) {
                const inset = layerSettings[1]
                studio.configureScene(layer.source, inset.source, inset.size, inset.x, inset.y, inset.opacity)
            } else if (index === 1) {
                studio.configureScene(studio.scene.background, layer.source, layer.size, layer.x, layer.y, layer.opacity)
            } else {
                studio.configureLayer(index - 2, layer.source, layer.size, layer.x, layer.y, layer.opacity, layer.visible)
            }
        }

        function updateColor(changes) {
            if (!studio.sceneEditable || studio.preview !== studio.sceneEditorSlot || settings.source < 0)
                return
            const color = Object.assign({}, colorSettings, changes)
            studio.adjustLayerColor(selectedLayer, color.brightness, color.contrast, color.saturation, color.hue, color.bypass)
        }

        function updateChroma(mode, angle) {
            if (studio.sceneEditable && studio.preview === studio.sceneEditorSlot && settings.source >= 0)
                studio.adjustLayerChroma(selectedLayer, mode, angle)
        }

        TabBar {
            Layout.fillWidth: true
            currentIndex: sceneInspector.selectedLayer
            onCurrentIndexChanged: {
                if (currentIndex >= 0)
                    sceneInspector.selectedLayer = currentIndex
            }
            LayerTab { text: "Base"; Accessible.name: "Background layer" }
            LayerTab { text: "PiP"; Accessible.name: "Picture-in-picture layer" }
            LayerTab { text: "Layer 3" }
            LayerTab { text: "Layer 4"; Accessible.name: "Layer 4, top" }
        }
        ColumnLayout {
            Layout.fillWidth: true
            enabled: studio.preview === studio.sceneEditorSlot
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                visible: !sceneInspector.colorMode && !sceneInspector.chromaMode
                ComboBox {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    implicitHeight: 34
                    model: sceneInspector.sourceChoices
                    textRole: "name"
                    valueRole: "slot"
                    currentIndex: sceneInspector.sourceChoices.findIndex(input => input.slot === sceneInspector.settings.source)
                    Accessible.name: "Layer source"
                    onActivated: sceneInspector.updateLayer(sceneInspector.selectedLayer, {source: currentValue})
                }
                CheckBox {
                    visible: sceneInspector.selectedLayer >= 2
                    text: "Visible"
                    checked: sceneInspector.settings.visible === true
                    onToggled: sceneInspector.updateLayer(sceneInspector.selectedLayer, {visible: checked})
                }
                ActionButton {
                    visible: sceneInspector.selectedLayer >= 2
                    compact: true
                    text: "Swap"
                    Accessible.name: "Swap the two additional layers"
                    ToolTip.visible: hovered
                    ToolTip.text: "Swap layers 3 and 4"
                    onClicked: {
                        studio.swapLayers()
                        sceneInspector.selectedLayer = 5 - sceneInspector.selectedLayer
                    }
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                visible: sceneInspector.canTransform && !sceneInspector.cropping && !sceneInspector.colorMode && !sceneInspector.chromaMode
                Repeater {
                    model: [
                        { label: "Horizontal (%)", key: "x", minimum: 0 },
                        { label: "Vertical (%)", key: "y", minimum: 0 },
                        { label: "Size (%)", key: "size", minimum: 10 },
                        { label: "Opacity (%)", key: "opacity", minimum: 0 }
                    ]
                    delegate: ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 4
                        Label { text: modelData.label; color: window.dim }
                        SpinBox {
                            Layout.fillWidth: true
                            implicitHeight: 34
                            from: modelData.minimum
                            to: modelData.key === "size" && sceneInspector.selectedLayer === 1 ? 65 : 100
                            value: sceneInspector.settings[modelData.key] ?? 0
                            editable: true
                            Accessible.name: modelData.label
                            onValueModified: sceneInspector.updateLayer(sceneInspector.selectedLayer, {[modelData.key]: value})
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: sceneInspector.canTransform && !sceneInspector.cropping && !sceneInspector.colorMode && !sceneInspector.chromaMode
                ComboBox {
                    Layout.fillWidth: true
                    implicitHeight: 34
                    objectName: "liveforgeHorizontalAlignment"
                    model: ["Horizontal align", "Left", "Center", "Right"]
                    Accessible.name: "Horizontal layer alignment"
                    onActivated: index => {
                        if (index > 0)
                            sceneInspector.updateLayer(sceneInspector.selectedLayer, {x: (index - 1) * 50})
                        currentIndex = 0
                    }
                }
                ComboBox {
                    Layout.fillWidth: true
                    implicitHeight: 34
                    model: ["Vertical align", "Top", "Center", "Bottom"]
                    Accessible.name: "Vertical layer alignment"
                    onActivated: index => {
                        if (index > 0)
                            sceneInspector.updateLayer(sceneInspector.selectedLayer, {y: (index - 1) * 50})
                        currentIndex = 0
                    }
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                visible: sceneInspector.cropping && sceneInspector.settings.source >= 0
                Repeater {
                    model: [{ name: "Crop left (%)", key: "left" }, { name: "Crop top (%)", key: "top" },
                            { name: "Crop right (%)", key: "right" }, { name: "Crop bottom (%)", key: "bottom" }]
                    delegate: ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 4
                        Label { text: modelData.name; color: window.dim }
                        SpinBox {
                            Layout.fillWidth: true
                            implicitHeight: 34
                            to: 45
                            editable: true
                            value: sceneInspector.transformSettings[modelData.key]
                            Accessible.name: modelData.name
                            onValueModified: sceneInspector.updateTransform(sceneInspector.selectedLayer, {[modelData.key]: value})
                        }
                    }
                }
                ComboBox {
                    Layout.fillWidth: true
                    model: ["0°", "90° clockwise", "180°", "90° counterclockwise"]
                    currentIndex: sceneInspector.transformSettings.rotation
                    Accessible.name: "Layer rotation"
                    onActivated: sceneInspector.updateTransform(sceneInspector.selectedLayer, {rotation: currentIndex})
                }
                ActionButton {
                    compact: true
                    text: "Reset transform"
                    onClicked: sceneInspector.updateTransform(sceneInspector.selectedLayer,
                                                               {left: 0, top: 0, right: 0, bottom: 0, rotation: 0})
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: sceneInspector.colorMode && sceneInspector.settings.source >= 0
                RowLayout {
                    Layout.fillWidth: true
                    CheckBox {
                        text: "Bypass color"
                        checked: sceneInspector.colorSettings.bypass
                        onToggled: sceneInspector.updateColor({bypass: checked})
                    }
                    Item { Layout.fillWidth: true }
                    ActionButton {
                        compact: true
                        text: "Reset color"
                        onClicked: sceneInspector.updateColor({brightness: 0, contrast: 100, saturation: 100, hue: 0, bypass: false})
                    }
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 12
                    rowSpacing: 6
                    Repeater {
                        model: [
                            {label: "Brightness", key: "brightness", from: -100, to: 100},
                            {label: "Contrast", key: "contrast", from: 0, to: 200},
                            {label: "Saturation", key: "saturation", from: 0, to: 200},
                            {label: "Hue", key: "hue", from: -100, to: 100}
                        ]
                        delegate: ColumnLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            spacing: 0
                            RowLayout {
                                Layout.fillWidth: true
                                Label { text: modelData.label; color: window.dim }
                                Item { Layout.fillWidth: true }
                                Label {
                                    readonly property int level: sceneInspector.colorSettings[modelData.key]
                                    text: modelData.key === "hue" ? Math.round(level * 1.8) + "°" : level + "%"
                                    color: window.dim
                                }
                            }
                            Slider {
                                Layout.fillWidth: true
                                implicitHeight: 30
                                Accessible.name: modelData.label
                                from: modelData.from
                                to: modelData.to
                                stepSize: 1
                                value: sceneInspector.colorSettings[modelData.key]
                                enabled: !sceneInspector.colorSettings.bypass
                                onPressedChanged: pressed ? studio.beginSceneEdit() : studio.endSceneEdit()
                                onMoved: sceneInspector.updateColor({[modelData.key]: Math.round(value)})
                            }
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: sceneInspector.chromaMode && sceneInspector.settings.source >= 0
                ComboBox {
                    Layout.fillWidth: true
                    Accessible.name: "Chroma key color"
                    model: ["Off", "Green", "Blue"]
                    currentIndex: sceneInspector.chromaSettings.mode
                    enabled: studio.chromaAvailable && sceneInspector.chromaSourceSupported
                    onActivated: sceneInspector.updateChroma(currentIndex, sceneInspector.chromaSettings.angle)
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: studio.chromaAvailable && sceneInspector.chromaSourceSupported
                    Label { text: "Tolerance"; color: window.dim }
                    Item { Layout.fillWidth: true }
                    Label { text: sceneInspector.chromaSettings.angle + "°"; color: window.dim }
                }
                Slider {
                    Layout.fillWidth: true
                    Accessible.name: "Chroma key tolerance"
                    visible: studio.chromaAvailable && sceneInspector.chromaSourceSupported
                    enabled: sceneInspector.chromaSettings.mode !== 0
                    from: 0
                    to: 90
                    stepSize: 1
                    value: sceneInspector.chromaSettings.angle
                    onPressedChanged: pressed ? studio.beginSceneEdit() : studio.endSceneEdit()
                    onMoved: sceneInspector.updateChroma(sceneInspector.chromaSettings.mode, Math.round(value))
                }
                Label {
                    Layout.fillWidth: true
                    visible: !studio.chromaAvailable || !sceneInspector.chromaSourceSupported
                    text: studio.chromaAvailable ? "Chroma key is available for video layers."
                                                 : "Chroma key requires the GStreamer alpha plugin."
                    wrapMode: Text.Wrap
                    color: window.dim
                }
                ActionButton {
                    visible: (!studio.chromaAvailable || !sceneInspector.chromaSourceSupported)
                             && sceneInspector.chromaSettings.mode !== 0
                    compact: true
                    text: "Turn key off"
                    onClicked: sceneInspector.updateChroma(0, sceneInspector.chromaSettings.angle)
                }
            }
            Label {
                Layout.fillWidth: true
                visible: (sceneInspector.colorMode || sceneInspector.chromaMode) && sceneInspector.settings.source < 0
                text: "Choose a layer with a source."
                wrapMode: Text.Wrap
                color: window.dim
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
        id: sceneNameDialog
        property int slot: -1
        anchors.centerIn: parent
        width: 360
        title: "Rename scene"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            sceneName.forceActiveFocus()
            sceneName.selectAll()
        }
        onAccepted: studio.renameScene(slot, sceneName.text)
        contentItem: EditorField {
            id: sceneName
            maximumLength: 80
            Accessible.name: "Scene name"
            onAccepted: if (text.trim().length > 0) sceneNameDialog.accept()
        }
        Binding {
            target: sceneNameDialog.standardButton(Dialog.Ok)
            property: "enabled"
            value: sceneName.text.trim().length > 0
        }
    }
    Dialog {
        id: removeSceneDialog
        property int slot: -1
        anchors.centerIn: parent
        width: 360
        title: "Remove scene?"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: studio.removeScene(slot)
        contentItem: Label {
            text: 'Remove “' + window.inputLabel(removeSceneDialog.slot) + '” from this project?'
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
        }
    }
    Dialog {
        id: playlistDialog
        anchors.centerIn: parent
        width: 610
        title: "Playlist"
        modal: false
        standardButtons: Dialog.Close
        function canEdit(row: int): bool {
            return row >= 0 && row < playlistList.count
                && (!studio.playlistRunning || row > studio.playlistIndex)
        }
        function fallbackChoices(): var {
            const stills = studio.mediaInputs.filter(input => input.image)
            const choices = [{name: "None", id: ""}]
            for (const input of stills) {
                const state = input.available ? "" : " · Unavailable"
                choices.push({name: input.name + state, id: input.id})
            }
            if (studio.playlistFallbackId && !stills.some(input => input.id === studio.playlistFallbackId))
                choices.push({name: "Missing still", id: studio.playlistFallbackId})
            return choices
        }
        function durationLabel(ms: real): string {
            if (!Number.isFinite(ms) || ms < 0)
                return ""
            const seconds = ms / 1000
            const minutes = Math.floor(seconds / 60)
            if (minutes === 0)
                return seconds.toFixed(1) + " s"
            const pad = part => String(part).padStart(2, "0")
            const wholeSeconds = pad(Math.floor(seconds) % 60)
            return minutes < 60 ? minutes + ":" + wholeSeconds
                                : Math.floor(minutes / 60) + ":" + pad(minutes % 60) + ":" + wholeSeconds
        }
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
                    text: {
                        const duration = playlistDialog.durationLabel(studio.playlistDurations[index] ?? -1)
                        const name = duration ? modelData + " · " + duration : modelData
                        if (studio.playlistIndex === index)
                            return name + (studio.program === 2 ? " · On Program" : " · Loading")
                        if (studio.nextPlaylistIndex === index)
                            return name + " · Up next"
                                + (studio.nextPlaylistStatus ? " · " + studio.nextPlaylistStatus : "")
                        return name
                    }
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
                ActionButton { text: "Add clips…"; onClicked: playlistFiles.open() }
                ActionButton {
                    text: "Trim…"
                    enabled: playlistDialog.canEdit(playlistList.currentIndex)
                    onClicked: {
                        playlistTrim.index = playlistList.currentIndex
                        playlistTrim.open()
                    }
                }
                ActionButton {
                    text: "Move up"
                    enabled: playlistDialog.canEdit(playlistList.currentIndex)
                             && playlistDialog.canEdit(playlistList.currentIndex - 1)
                    onClicked: {
                        const row = playlistList.currentIndex
                        studio.movePlaylistClip(row, row - 1)
                        playlistList.currentIndex = row - 1
                    }
                }
                ActionButton {
                    text: "Move down"
                    enabled: playlistDialog.canEdit(playlistList.currentIndex)
                             && playlistDialog.canEdit(playlistList.currentIndex + 1)
                    onClicked: {
                        const row = playlistList.currentIndex
                        studio.movePlaylistClip(row, row + 1)
                        playlistList.currentIndex = row + 1
                    }
                }
                ActionButton {
                    text: "Remove"
                    enabled: playlistDialog.canEdit(playlistList.currentIndex)
                    onClicked: studio.removePlaylistClip(playlistList.currentIndex)
                }
                Item { Layout.fillWidth: true }
                ActionButton {
                    text: "Schedule…"
                    onClicked: rundownDialog.open()
                }
            }
            RowLayout {
                CheckBox {
                    text: "Repeat playlist"
                    checked: studio.playlistRepeat
                    onToggled: studio.playlistRepeat = checked
                }
                ComboBox {
                    Layout.preferredWidth: 175
                    model: ["End on black", "Return to Program"]
                    currentIndex: studio.playlistRestoreProgram ? 1 : 0
                    enabled: !studio.playlistRepeat
                    Accessible.name: "When the playlist ends"
                    onActivated: studio.playlistRestoreProgram = currentIndex === 1
                }
                Item { Layout.fillWidth: true }
                ActionButton {
                    text: "Next clip"
                    visible: studio.playlistRunning
                    enabled: studio.nextPlaylistIndex >= 0 && studio.nextPlaylistIndex !== studio.playlistIndex
                    onClicked: studio.nextPlaylistClip()
                }
                ActionButton {
                    text: "Dry run…"
                    visible: !studio.playlistRunning
                    enabled: playlistList.count > 0 && !studio.playlistRunning
                    onClicked: {
                        rehearsalDialog.actions = studio.rehearsePlaylist(Math.max(0, playlistList.currentIndex))
                        rehearsalDialog.open()
                    }
                }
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
            RowLayout {
                Label { text: "Fallback still" }
                ComboBox {
                    Layout.preferredWidth: 245
                    model: playlistDialog.fallbackChoices()
                    textRole: "name"
                    valueRole: "id"
                    currentIndex: model.findIndex(choice => choice.id === studio.playlistFallbackId)
                    Accessible.name: "Fallback still when the playlist runs out of playable clips"
                    onActivated: studio.playlistFallbackId = currentValue
                }
                Label {
                    Layout.fillWidth: true
                    text: "Used when no remaining clip plays."
                    wrapMode: Text.Wrap
                }
            }
        }
    }
    Dialog {
        id: rundownDialog
        objectName: "liveforgeRundownSchedule"
        anchors.centerIn: parent
        width: Math.min(740, window.width - 64)
        title: "Rundown schedule"
        standardButtons: Dialog.Close
        contentItem: ColumnLayout {
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                CheckBox {
                    text: "Arm schedule"
                    checked: studio.rundownArmed
                    onToggled: studio.rundownArmed = checked
                }
                CheckBox {
                    text: "Hold starts"
                    checked: studio.rundownHeld
                    enabled: studio.rundownArmed
                    onToggled: studio.rundownHeld = checked
                }
                Item { Layout.fillWidth: true }
                ActionButton {
                    text: "Save project"
                    enabled: !studio.rundownSaved
                    onClicked: {
                        if (studio.hasProject)
                            studio.saveCurrentProject()
                        else
                            saveProjectDialog.open()
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                text: studio.rundownStatus
                color: window.dim
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: studio.rundownArmed && !studio.rundownSaved
                text: "Saved armed schedules run and resume when this project opens."
                wrapMode: Text.WordWrap
            }
            ListView {
                id: rundownList
                Layout.fillWidth: true
                Layout.preferredHeight: 240
                clip: true
                model: studio.rundownStarts
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: scheduledRow
                    required property int index
                    required property var modelData
                    width: ListView.view.width
                    highlighted: ListView.isCurrentItem
                    onClicked: rundownList.currentIndex = index
                    text: modelData.local + " · " + modelData.zone + " · " + modelData.mode
                        + "\n" + (modelData.clip || "Missing clip") + " · " + modelData.state
                        + (modelData.conflict ? " · Time conflict" : "")
                    contentItem: Label {
                        text: scheduledRow.text
                        color: window.ink
                        elide: Text.ElideRight
                    }
                    background: Rectangle {
                        radius: 5
                        color: scheduledRow.highlighted ? "#2d3c33" : scheduledRow.hovered ? "#242b25" : "transparent"
                        border.color: scheduledRow.highlighted ? window.green : "transparent"
                    }
                }
                Label {
                    anchors.centerIn: parent
                    visible: rundownList.count === 0
                    text: "No scheduled starts."
                }
            }
            RowLayout {
                ActionButton {
                    text: "Add start…"
                    enabled: playlistList.count > 0
                    onClicked: scheduledStart.open()
                }
                ActionButton {
                    text: "Remove start"
                    enabled: rundownList.currentIndex >= 0 && rundownList.currentIndex < rundownList.count
                    onClicked: studio.removeRundownStart(studio.rundownStarts[rundownList.currentIndex].id)
                }
            }
        }
    }
    Dialog {
        id: scheduledStart
        objectName: "liveforgeScheduledStart"
        anchors.centerIn: parent
        width: 520
        title: "Schedule a playlist start"
        modal: true
        property string error: ""
        onOpened: {
            scheduledClip.currentIndex = Math.max(0, playlistList.currentIndex)
            scheduledTime.text = Qt.formatDateTime(new Date(Date.now() + 60000), "yyyy-MM-dd HH:mm:ss")
            scheduledZone.text = studio.rundownDefaultZone()
            error = ""
        }
        contentItem: GridLayout {
            columns: 2
            columnSpacing: 12
            rowSpacing: 8
            Label { text: "First clip" }
            ComboBox {
                id: scheduledClip
                Layout.fillWidth: true
                model: studio.playlistNames
                Accessible.name: "First clip"
            }
            Label { text: "Local time" }
            TextField {
                id: scheduledTime
                Layout.fillWidth: true
                placeholderText: "YYYY-MM-DD HH:MM:SS"
                Accessible.name: "Local date and time"
            }
            Label { text: "IANA time zone" }
            TextField {
                id: scheduledZone
                Layout.fillWidth: true
                placeholderText: "America/Argentina/Buenos_Aires"
                Accessible.name: "IANA time zone"
            }
            Label { text: "Repeated time" }
            ComboBox {
                id: scheduledOccurrence
                Layout.fillWidth: true
                model: ["Ask me to choose", "First occurrence", "Second occurrence"]
                Accessible.name: "Repeated local time"
            }
            Label { text: "Start behavior" }
            ComboBox {
                id: scheduledMode
                Layout.fillWidth: true
                model: ["Soft · Wait for the current playlist", "Hard · Interrupt the current playlist"]
                Accessible.name: "Start behavior"
            }
            Label { text: "Late window (s)" }
            SpinBox {
                id: scheduledGrace
                from: 0
                to: 3600
                value: 30
                editable: true
                Accessible.name: "Late window in seconds"
            }
            Label {
                Layout.columnSpan: 2
                Layout.fillWidth: true
                visible: text.length > 0
                text: scheduledStart.error
                wrapMode: Text.WordWrap
            }
        }
        footer: RowLayout {
            spacing: 8
            Item { Layout.fillWidth: true }
            ActionButton {
                text: "Cancel"
                onClicked: scheduledStart.reject()
            }
            ActionButton {
                text: "Add start"
                accent: true
                onClicked: {
                    scheduledStart.error = studio.addRundownStart(scheduledClip.currentIndex,
                        scheduledTime.text, scheduledZone.text, scheduledOccurrence.currentIndex,
                        scheduledMode.currentIndex === 1, scheduledGrace.value)
                    if (!scheduledStart.error)
                        scheduledStart.accept()
                }
            }
        }
    }
    Dialog {
        id: playlistTrim
        objectName: "liveforgePlaylistTrim"
        anchors.centerIn: parent
        width: 440
        title: "Trim playlist clip"
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        property int index: -1
        readonly property real start: milliseconds(trimIn.text, 0)
        readonly property real end: milliseconds(trimOut.text, -1)
        readonly property bool valid: start >= 0 && (end === -1 || end > start)
        function milliseconds(text: string, unset: int): real {
            const normalized = text.trim().replace(",", ".")
            if (!normalized)
                return unset
            if (!/^[0-9]+([.][0-9]{1,3})?$/.test(normalized))
                return -2
            const value = Math.round(Number(normalized) * 1000)
            const maxMilliseconds = Math.floor(Math.pow(2, 63) / 1000000)
            return value <= maxMilliseconds ? value : -2
        }
        onOpened: {
            const range = studio.playlistRange(index)
            trimIn.text = String(range.inMs / 1000)
            trimOut.text = range.outMs >= 0 ? String(range.outMs / 1000) : ""
            trimIn.forceActiveFocus()
            trimIn.selectAll()
        }
        Binding {
            target: playlistTrim.standardButton(Dialog.Ok)
            property: "enabled"
            value: playlistTrim.valid && playlistDialog.canEdit(playlistTrim.index)
        }
        onAccepted: studio.setPlaylistRange(index, start, end)
        contentItem: GridLayout {
            columns: 2
            columnSpacing: 12
            rowSpacing: 8
            Label { text: "In (seconds)" }
            EditorField { id: trimIn; Layout.fillWidth: true; Accessible.name: "Clip in point in seconds" }
            Label { text: "Out (seconds)" }
            EditorField {
                id: trimOut
                Layout.fillWidth: true
                placeholderText: "End of clip"
                Accessible.name: "Clip out point in seconds"
            }
            Label {
                Layout.columnSpan: 2
                Layout.fillWidth: true
                visible: !playlistTrim.valid
                text: "Enter seconds with up to three decimals. Out must be after In."
                color: window.red
                wrapMode: Text.WordWrap
            }
        }
    }
    Dialog {
        id: rehearsalDialog
        anchors.centerIn: parent
        width: 560
        title: "Playlist dry run"
        standardButtons: Dialog.Close
        property var actions: []
        contentItem: ColumnLayout {
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: "File access is checked here. Codecs are checked during playback."
                color: window.dim
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(280, rehearsalDialog.actions.length * 46)
                clip: true
                model: rehearsalDialog.actions
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    readonly property string range: modelData.inMs > 0 || modelData.outMs >= 0
                        ? " · " + (modelData.inMs / 1000) + " s → "
                          + (modelData.outMs >= 0 ? (modelData.outMs / 1000) + " s" : "end")
                        : ""
                    readonly property string duration: playlistDialog.durationLabel(modelData.durationMs ?? -1)
                    text: modelData.name ? modelData.action + " · " + modelData.name + range
                                          + (duration ? " · " + duration : "") : modelData.action
                    ToolTip.visible: hovered && !!modelData.path
                    ToolTip.text: modelData.path || ""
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
        onAccepted: studio.recordTo(selectedFile, programRecordProfile.currentIndex)
    }
    Dialog {
        id: programRecordOptions
        objectName: "liveforgeProgramRecordOptions"
        anchors.centerIn: parent
        width: 420
        title: "Recorder A"
        footer: DialogButtonBox {
            ActionButton {
                text: "Cancel"
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            ActionButton {
                text: "Choose file…"
                accent: true
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: recordDialog.open()
        contentItem: ComboBox {
            id: programRecordProfile
            model: studio.recordingProfiles
            Accessible.name: "Recorder A video profile"
        }
    }
    Dialog {
        id: micDialog
        objectName: "liveforgeAudioMixer"
        anchors.centerIn: parent
        width: Math.min(800, window.width - 40)
        title: "Audio mixer"
        standardButtons: Dialog.Close
        readonly property var auxiliaryExclusions: {
            const channels = [{ name: "None", slot: -2 }].concat(studio.audioChannels)
            if (!channels.some(channel => channel.slot === studio.auxiliaryExcludedSource))
                channels.push({ name: "Unavailable source", slot: studio.auxiliaryExcludedSource })
            return channels
        }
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
                    CheckBox {
                        Layout.minimumWidth: 88
                        Layout.preferredWidth: 88
                        checked: channel.settings.auxiliary === true
                        text: "Aux 1"
                        Accessible.name: "Send " + channel.modelData.name + " to Aux 1"
                        onToggled: studio.setAuxiliarySend(channel.modelData.slot, checked)
                    }
                    ActionButton {
                        compact: true
                        text: "PFL"
                        accent: studio.monitorSource === channel.modelData.slot && !studio.monitorAfterFader
                        Accessible.name: (accent ? "Stop listening to " : "Listen before the fader to ") + channel.modelData.name
                        onClicked: studio.listenTo(channel.modelData.slot, false)
                    }
                    ActionButton {
                        compact: true
                        text: "AFL"
                        accent: studio.monitorSource === channel.modelData.slot && studio.monitorAfterFader
                        Accessible.name: (accent ? "Stop listening to " : "Listen after the fader to ") + channel.modelData.name
                        onClicked: studio.listenTo(channel.modelData.slot, true)
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Aux 1 excludes"; Layout.preferredWidth: 124 }
                ComboBox {
                    Layout.preferredWidth: 220
                    model: micDialog.auxiliaryExclusions
                    textRole: "name"
                    valueRole: "slot"
                    currentIndex: micDialog.auxiliaryExclusions.findIndex(
                        channel => channel.slot === studio.auxiliaryExcludedSource)
                    Accessible.name: "Source excluded from Aux 1"
                    onActivated: studio.setAuxiliaryExcludedSource(currentValue)
                }
                ActionButton {
                    compact: true
                    accent: studio.monitorAuxiliary
                    text: accent ? "Stop Aux 1 monitor" : "Listen to Aux 1"
                    onClicked: studio.listenToAuxiliary()
                }
                Item { Layout.fillWidth: true }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: window.edge }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.preferredWidth: 148
                    text: "Monitor · " + studio.monitorState
                    color: studio.monitorState === "Error" ? window.red : window.dim
                }
                LevelMeter {
                    Layout.preferredWidth: 70
                    value: studio.monitorPeak
                    Accessible.name: "Monitor peak"
                }
                Slider {
                    Layout.fillWidth: true
                    from: 0
                    to: 1
                    value: studio.monitorVolume
                    Accessible.name: "Monitor volume"
                    onMoved: studio.setMonitorVolume(value)
                }
                Label {
                    Layout.maximumWidth: 175
                    text: studio.monitorOutputName
                    color: window.dim
                    elide: Text.ElideRight
                }
                ActionButton {
                    compact: true
                    text: "Output…"
                    Accessible.name: "Choose the PFL audio output"
                    onClicked: monitorOutputDialog.open()
                }
            }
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
                    text: "Guest returns…"
                    onClicked: guestReturnsDialog.open()
                }
                ActionButton {
                    compact: true
                    text: studio.tone ? "Mute test tone" : "Enable test tone"
                    onClicked: studio.setTone(!studio.tone)
                }
            }
        }
    }
    Dialog {
        id: guestReturnsDialog
        objectName: "liveforgeGuestReturns"
        anchors.centerIn: parent
        width: Math.min(790, window.width - 40)
        title: "Guest returns"
        modal: false
        standardButtons: Dialog.Close
        property var outputs: []
        onOpened: outputs = studio.guestReturnOutputs()
        contentItem: ColumnLayout {
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: "Returns use the sources sent to Aux 1. Exclude each guest’s own source and choose a separate audio output."
                    color: window.dim
                    wrapMode: Text.WordWrap
                }
                ActionButton {
                    compact: true
                    text: "Refresh outputs"
                    onClicked: guestReturnsDialog.outputs = studio.guestReturnOutputs()
                }
            }
            Label {
                Layout.fillWidth: true
                visible: guestReturnsDialog.outputs.length === 0
                text: "No audio outputs found."
                color: window.red
                wrapMode: Text.WordWrap
            }
            Repeater {
                model: studio.guestReturns.length
                delegate: RowLayout {
                    id: guestRow
                    required property int index
                    readonly property var route: studio.guestReturns[index]
                    Layout.fillWidth: true
                    spacing: 10
                    Label {
                        Layout.preferredWidth: 58
                        text: "Guest " + (guestRow.index + 1)
                        font.weight: Font.DemiBold
                    }
                    ComboBox {
                        id: guestSource
                        Layout.fillWidth: true
                        Layout.preferredWidth: 210
                        visible: !guestRow.route.active
                        textRole: "name"
                        valueRole: "slot"
                        model: [{ name: "Source to exclude…", slot: -2 }].concat(studio.audioChannels)
                        onModelChanged: currentIndex = 0
                        Accessible.name: "Source excluded from guest " + (guestRow.index + 1)
                    }
                    ComboBox {
                        id: guestOutput
                        Layout.fillWidth: true
                        Layout.preferredWidth: 210
                        visible: !guestRow.route.active
                        model: ["Audio output…"].concat(guestReturnsDialog.outputs)
                        onModelChanged: currentIndex = 0
                        Accessible.name: "Audio output for guest " + (guestRow.index + 1)
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: guestRow.route.active
                        text: "Excludes " + guestRow.route.source
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: guestRow.route.active
                        text: guestRow.route.output
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.preferredWidth: 72
                        text: guestRow.route.state
                        color: guestRow.route.error ? window.red : guestRow.route.active ? window.green : window.dim
                    }
                    ActionButton {
                        compact: true
                        Layout.preferredWidth: 72
                        text: guestRow.route.active ? "Stop" : "Start"
                        enabled: guestRow.route.active || (guestSource.currentIndex > 0 && guestOutput.currentIndex > 0)
                        Accessible.name: text + " guest return " + (guestRow.index + 1)
                        onClicked: {
                            if (guestRow.route.active)
                                studio.stopGuestReturn(guestRow.index)
                            else
                                studio.startGuestReturn(guestRow.index, guestSource.currentValue,
                                                        guestOutput.currentIndex - 1)
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                text: studio.notice
                visible: text.length > 0
                color: window.dim
                wrapMode: Text.WordWrap
            }
        }
    }
    Dialog {
        id: monitorOutputDialog
        anchors.centerIn: parent
        width: Math.min(460, window.width - 40)
        title: "Monitor output"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            monitorOutputChoice.model = studio.monitorOutputs()
            monitorOutputChoice.currentIndex = -1
        }
        onAccepted: studio.selectMonitorOutput(monitorOutputChoice.currentIndex)
        Binding {
            target: monitorOutputDialog.standardButton(Dialog.Ok)
            property: "enabled"
            value: monitorOutputChoice.currentIndex >= 0
        }
        contentItem: ComboBox {
            id: monitorOutputChoice
            displayText: currentIndex >= 0 ? currentText : "Select a monitor output"
            Accessible.name: "Monitor audio output"
        }
    }
    Dialog {
        id: backupAudioDialog
        anchors.centerIn: parent
        width: 440
        title: "Recorder B"
        footer: DialogButtonBox {
            ActionButton {
                text: "Cancel"
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            ActionButton {
                text: "Choose file…"
                accent: true
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: backupRecordDialog.open()
        onOpened: {
            backupClip.checked = studio.auxiliaryClip
            backupMic.checked = studio.auxiliaryMic
        }
        contentItem: ColumnLayout {
            ComboBox {
                id: backupProfile
                Layout.fillWidth: true
                model: studio.recordingProfiles
                Accessible.name: "Recorder B video profile"
            }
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
        onAccepted: {
            studio.auxiliaryClip = backupClip.checked
            studio.auxiliaryMic = backupMic.checked
            studio.recordBackupTo(selectedFile, backupAudio.currentIndex === 1, backupProfile.currentIndex)
        }
    }
    Dialog {
        id: recordingStorageDialog
        anchors.centerIn: parent
        width: 420
        title: "Recording storage"
        standardButtons: Dialog.Close
        property url folder
        property var storageInfo: ({})

        function refresh() {
            if (folder.toString().length)
                storageInfo = studio.recordingStorage(folder, estimatedRecorders.value, estimatedProfile.currentIndex)
        }
        onOpened: refresh()
        contentItem: ColumnLayout {
            ComboBox {
                id: estimatedProfile
                Layout.fillWidth: true
                model: studio.recordingProfiles
                Accessible.name: "Video profile used for the storage estimate"
                onActivated: recordingStorageDialog.refresh()
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Simultaneous recordings"; Layout.fillWidth: true }
                SpinBox {
                    id: estimatedRecorders
                    from: 1
                    to: studio.recorderLimit
                    Accessible.name: "Number of simultaneous recordings"
                    onValueModified: recordingStorageDialog.refresh()
                }
            }
            ActionButton { text: "Choose folder…"; onClicked: storageFolderPicker.open() }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: recordingStorageDialog.storageInfo.folder || recordingStorageDialog.storageInfo.error || ""
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
            }
            Label {
                Layout.fillWidth: true
                visible: recordingStorageDialog.storageInfo.available !== undefined
                text: "%1 free · about %2 per hour\nEstimated recording time %3 h %4 min"
                    .arg(recordingStorageDialog.storageInfo.available || "").arg(recordingStorageDialog.storageInfo.perHour || "")
                    .arg(recordingStorageDialog.storageInfo.hours || "").arg(recordingStorageDialog.storageInfo.minutes || "")
                wrapMode: Text.Wrap
            }
        }
    }
    FolderDialog {
        id: storageFolderPicker
        title: "Choose the recording folder"
        onAccepted: {
            recordingStorageDialog.folder = selectedFolder
            recordingStorageDialog.refresh()
        }
    }
    Dialog {
        id: isoSourceDialog
        anchors.centerIn: parent
        width: 470
        title: "Isolated recordings"
        standardButtons: Dialog.Close
        readonly property var sources: {
            const ready = ["Clip playing", "Clip paused"]
            const candidates = []
            if (!studio.playlistRunning && ready.includes(studio.sourceState))
                candidates.push({name: "Clip", slot: 2})
            studio.cameraInputs.forEach((camera, index) => {
                if (camera.state === "Ready")
                    candidates.push({name: window.inputLabel(3 + index), slot: 3 + index})
            })
            studio.mediaInputs.forEach(input => {
                if (input.available && !input.image && !input.web && !input.screen && !input.replacing
                    && ["Playing", "Paused"].includes(input.state))
                    candidates.push({name: input.name, slot: input.slot})
            })
            return candidates.filter(input => !studio.isolatedRecordings.some(output => output.source === input.slot))
        }
        contentItem: ColumnLayout {
            Repeater {
                model: studio.isolatedRecordings
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            text: window.inputLabel(modelData.source) + " · " + modelData.state
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: modelData.height + "p · " +
                                  (modelData.audio ? "Source audio · " : "Video only · ") + modelData.path
                            textFormat: Text.PlainText
                            color: window.dim
                            elide: Text.ElideMiddle
                            ToolTip.visible: pathHover.hovered
                            ToolTip.text: modelData.path
                            HoverHandler { id: pathHover }
                        }
                    }
                    ActionButton {
                        compact: true
                        text: "Stop"
                        Accessible.name: "Stop ISO for " + window.inputLabel(modelData.source)
                        enabled: modelData.state !== "Finalizing"
                        onClicked: studio.stopIso(modelData.source)
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: isoSource
                    Layout.fillWidth: true
                    model: isoSourceDialog.sources
                    textRole: "name"
                    valueRole: "slot"
                    Accessible.name: "ISO source"
                }
                ActionButton {
                    text: "Choose file…"
                    enabled: isoSource.currentIndex >= 0 && studio.isolatedRecordings.length < studio.recorderLimit - 2
                    onClicked: {
                        isoFileDialog.source = isoSource.currentValue
                        isoFileDialog.audio = isoAudio.checked
                        isoFileDialog.profile = isoProfile.currentIndex
                        isoFileDialog.open()
                    }
                }
            }
            ComboBox {
                id: isoProfile
                Layout.fillWidth: true
                model: studio.recordingProfiles
                Accessible.name: "ISO video profile"
            }
            CheckBox {
                id: isoAudio
                text: "Include source audio when available"
            }
            Label {
                visible: isoSourceDialog.sources.length === 0
                text: "Load another video or camera to start an isolated recording."
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }
    }
    FileDialog {
        id: isoFileDialog
        property int source: -1
        property bool audio: false
        property int profile: 0
        title: "Save the isolated recording"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "mkv"
        nameFilters: ["Matroska video (*.mkv)"]
        onAccepted: studio.recordIsoTo(selectedFile, source, audio, profile)
    }
    Dialog {
        id: streamDialog
        anchors.centerIn: parent
        width: 420
        title: "RTMP destination"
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
        id: srtDialog
        anchors.centerIn: parent
        width: 420
        title: "SRT destination"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: {
            studio.sendSrt(srtDestination.text)
            srtDestination.clear()
        }
        onRejected: srtDestination.clear()
        contentItem: TextField {
            id: srtDestination
            placeholderText: "srt://host:port"
            echoMode: TextInput.Password
            Accessible.name: "SRT caller destination URL"
        }
    }
    Dialog {
        id: systemCheckDialog
        anchors.centerIn: parent
        width: Math.min(650, window.width - 40)
        title: "System check"
        standardButtons: Dialog.Close
        property var checks: []
        onOpened: checks = studio.runtimeChecks()
        contentItem: ColumnLayout {
            spacing: 10
            Label {
                Layout.fillWidth: true
                text: "Use Preview and a short recording to test the devices and destinations for this show."
                color: window.dim
                wrapMode: Text.WordWrap
            }
            Repeater {
                model: systemCheckDialog.checks
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    Label {
                        Layout.preferredWidth: 208
                        text: modelData.name
                        wrapMode: Text.WordWrap
                    }
                    Label {
                        Layout.fillWidth: true
                        text: modelData.detail
                        color: !modelData.available && modelData.required ? window.red : window.dim
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }
    }
    Dialog {
        id: screenShareDialog
        anchors.centerIn: parent
        width: 375
        title: "Share a screen or window"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: studio.addScreenInput(showScreenCursor.checked)
        contentItem: CheckBox {
            id: showScreenCursor
            text: "Show pointer"
            checked: true
        }
    }
    Dialog {
        id: desktopPicker
        property string inputId
        anchors.centerIn: parent
        width: 460
        title: "Choose a screen or window"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: desktopTarget.forceActiveFocus()
        onAccepted: studio.shareDesktopTarget(inputId, desktopTarget.currentValue)
        Binding {
            target: desktopPicker.standardButton(Dialog.Ok)
            property: "enabled"
            value: desktopTarget.currentIndex >= 0
        }
        contentItem: ComboBox {
            id: desktopTarget
            textRole: "name"
            valueRole: "id"
            displayText: currentIndex < 0 ? "Select a display or window" : currentText
            Accessible.name: "Screen capture target"
        }
    }
    Dialog {
        id: camerasDialog
        anchors.centerIn: parent
        width: 475
        title: "Camera assignments"
        standardButtons: Dialog.Close
        readonly property var camera: studio.cameraInputs[Math.max(0, cameraSlot.currentIndex)]
        function selectCurrentAudio() {
            cameraSoundList.currentIndex = Math.max(0, cameraSoundList.find(camera.audioName))
        }
        contentItem: ColumnLayout {
            spacing: 8
            ComboBox {
                id: cameraSlot
                Layout.fillWidth: true
                model: ["Camera A", "Camera B"]
                Accessible.name: "Camera slot"
                onActivated: camerasDialog.selectCurrentAudio()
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
                    onClicked: {
                        deviceList.model = studio.cameras()
                        cameraSoundList.model = studio.cameraAudioDevices()
                        camerasDialog.selectCurrentAudio()
                    }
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
                            camerasDialog.selectCurrentAudio()
                        }
                    }
                }
            }
            Label { text: "Camera audio"; color: window.dim }
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: cameraSoundList
                    Layout.fillWidth: true
                    enabled: camerasDialog.camera.state === "Ready" || camerasDialog.camera.state === "Connecting"
                    Accessible.name: "Camera audio device"
                    onActivated: {
                        if (!studio.assignCameraAudio(cameraSlot.currentIndex, currentIndex))
                            camerasDialog.selectCurrentAudio()
                    }
                }
            }
        }
    }
    Dialog {
        id: replaceProjectDialog
        property var action
        anchors.centerIn: parent
        width: 400
        modal: true
        title: "Replace unsaved project?"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: {
            const replace = action
            action = undefined
            replace()
        }
        onRejected: action = undefined
        Label {
            width: parent.width
            text: "Opening another project discards changes to this one. Choose Cancel to go back and save it."
            wrapMode: Text.Wrap
        }
    }
    Dialog {
        id: recoveryDialog
        anchors.centerIn: parent
        width: 420
        modal: true
        title: "Recover unsaved project?"
        contentItem: Label {
            text: "LiveForge saved a recovery copy. Restore it as a separate project with Program in black and outputs stopped."
            wrapMode: Text.Wrap
        }
        footer: DialogButtonBox {
            Button {
                text: "Discard copy"
                onClicked: {
                    studio.discardProjectDraft()
                    recoveryDialog.close()
                }
            }
            Button {
                text: "Later"
                onClicked: recoveryDialog.close()
            }
            Button {
                text: "Restore"
                onClicked: {
                    recoveryDialog.close()
                    window.replaceProject(() => studio.restoreProjectDraft())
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
            studio.stopSrt()
            studio.stopRecording()
            studio.stopBackupRecording()
            studio.stopIso()
            if (!window.programRecording && !window.backupRecording && !window.isoRecording)
                window.close()
        }
        Label { text: "LiveForge will stop streaming and finalize the recording."; wrapMode: Text.Wrap }
    }
}
