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
    readonly property var videoFileFilters: ["Videos (*.mp4 *.mov *.mkv *.webm *.avi *.m4v *.mpg *.mpeg *.vob)", "All files (*)"]
    readonly property var sceneInputs: studio.builtInInputNames
    readonly property var switcherSources: sceneInputs.map((name, slot) => ({
            name, slot,
            state: slot === 2 ? studio.sourceState :
                   slot === 3 || slot === 4 ? studio.cameraInputs[slot - 3].state : "",
            available: slot === 2 ? ["Clip playing", "Clip paused", "Clip ended"].includes(studio.sourceState) :
                       slot === 3 || slot === 4 ? studio.cameraInputs[slot - 3].state === "Ready" : true
        })).filter(input => studio.enabledBuiltInInputs.includes(input.slot))
        .concat(studio.sceneCatalog, studio.mediaInputs.filter(input => input.loaded))
    function sourceKey(input: var): string {
        return input.id || "builtin:" + input.slot
    }
    readonly property var outputPictures: [{name: "Program", key: "program"}, {name: "Preview", key: "preview"},
                                            {name: "Multiview", key: "multiview"}]
        .concat(switcherSources.filter(input => !input.audioOnly && input.available !== false)
                  .map(input => ({name: input.name, key: window.sourceKey(input)})))

    property int inputGroup: 0
    readonly property var inputGroups: [
        { name: "All", matches: input => true },
        { name: "Cameras", matches: input => input.slot === 3 || input.slot === 4 },
        { name: "Media", matches: input => input.slot === 2 || (input.loaded && !input.screen && !input.network) },
        { name: "Audio", matches: input => input.audioOnly },
        { name: "Scenes", matches: input => input.isScene === true },
        { name: "Live sources", matches: input => input.screen || input.network }
    ]
    readonly property var visibleInputs: switcherSources.filter(inputGroups[inputGroup].matches)
    readonly property var videoTally: studio.videoTally
    function openCameras(slot: int) {
        studio.addBuiltInInput(slot + 3)
        cameraSlot.currentIndex = slot
        deviceList.model = studio.cameras()
        cameraSoundList.model = studio.cameraAudioDevices()
        camerasDialog.selectCurrentAudio()
        camerasDialog.open()
    }
    property alias showLibrary: libraryPanel.visible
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
    readonly property bool canTake: !studio.playlistRunning && !studio.transitioning
                                    && (studio.previewAudio >= 0 || studio.preview !== studio.program)
    readonly property int previewSceneIndex: studio.previewAudio >= 0 ? -1 : studio.sceneCatalog.findIndex(scene => scene.slot === studio.preview)

    function openSceneInspector(index: int) {
        studio.editScene(index)
        sceneInspector.open()
    }

    function renameInput(slot: int) {
        const scene = studio.sceneCatalog.find(entry => entry.slot === slot)
        if (scene) {
            sceneNameDialog.slot = slot
            sceneName.text = scene.name
            sceneNameDialog.open()
            return
        }
        inputNameDialog.slot = slot
        const entry = studio.mediaInputs.find(input => input.slot === slot)
        inputNameDialog.inputId = entry ? entry.id : ""
        inputName.text = window.inputLabel(slot)
        inputNameDialog.open()
    }

    function inputActions(slot: int): var {
        const actions = baseInputActions(slot)
        const input = studio.mediaInputs.find(entry => entry.slot === slot)
        if (input && input.sequenceKind)
            actions.unshift({ label: "Edit input playlist…", enabled: true, run: () => { inputListPanel.slot = slot; inputListPanel.open() } })
        if (!input || !input.audioOnly)
            actions.push({ label: "Zoom and framing…", enabled: true, run: () => {
                framingPanel.slot = slot; framingPanel.open()
            }})
        if (!input || !input.audioOnly)
            actions.push({ label: "Move, crop and resize...", enabled: !input || input.loaded, run: () => window.editInputContent(slot) })
        actions.push({ label: "Audio mixer…", enabled: true, run: () => micDialog.open() })
        actions.push({ label: "Audio buses…", enabled: true, run: () => audioBusPanel.open() })
        if (input && input.web)
            actions.unshift({ label: "Interact with page…", enabled: input.loaded, run: () => {
                browserPanel.slot = slot; browserPanel.open()
            }})
        if (input && input.document)
            actions.unshift({ label: "Document pages…", enabled: input.loaded, run: () => {
                documentPanel.slot = slot; documentPanel.open()
            }})
        actions.push({ label: "Close input…", enabled: true, run: () => window.requestCloseInput(slot) })
        return actions
    }

    function editInputContent(slot: int) {
        inputCanvasPanel.slot = slot
        inputCanvasPanel.selectedLayer = 0
        inputCanvasPanel.editing = true
        inputCanvasPanel.open()
    }

    function requestCloseInput(slot: int) {
        closeInputDialog.slot = slot
        closeInputDialog.open()
    }

    function baseInputActions(slot: int): var {
        const row = studio.sceneCatalog.findIndex(scene => scene.slot === slot)
        if (row >= 0) {
            const scene = studio.sceneCatalog[row]
            const canEdit = studio.canEditScene(slot)
            return [
                { label: "Edit scene…", enabled: canEdit, run: () => window.openSceneInspector(scene.index) },
                { label: "Rename scene…", enabled: true, run: () => window.renameInput(slot) },
                { label: "Scene layouts…", enabled: canEdit, run: () => window.openSceneLayouts(scene.index) },
                { label: "Duplicate scene", enabled: studio.sceneCatalog.length < studio.sceneLimit,
                  run: () => studio.createScene(slot) },
                { label: "Move left", enabled: row > 0, run: () => studio.moveScene(slot, -1) },
                { label: "Move right", enabled: row + 1 < studio.sceneCatalog.length,
                  run: () => studio.moveScene(slot, 1) },
            ]
        }
        const rename = { label: "Rename input…", enabled: true, run: () => window.renameInput(slot) }
        if (slot === 3 || slot === 4)
            return [{ label: "Camera settings…", enabled: true, run: () => window.openCameras(slot - 3) }, rename]

        if (slot === 2) {
            const playing = studio.sourceState === "Clip playing"
            return [
                { label: "Open clip…", enabled: !studio.playlistRunning, run: () => clipDialog.open() },
                { label: playing ? "Pause clip" : "Play clip",
                  enabled: !studio.playlistRunning && ["Clip playing", "Clip paused", "Clip ended"].includes(studio.sourceState),
                  run: () => studio.playClip(!playing) },
                rename
            ]
        }

        const input = studio.mediaInputs.find(entry => entry.slot === slot)
        if (!input)
            return []
        if (input.color)
            return [{ label: "Change color…", enabled: true, run: () => {
                inputColorDialog.slot = slot; inputColorDialog.selectedColor = input.color; inputColorDialog.open()
            }}, rename]
        if (input.audioCapture)
            return [{ label: "Restart audio input", enabled: input.loaded, run: () => {
                studio.playMediaInput(slot, false); studio.playMediaInput(slot, true)
            }}, rename]
        if (input.screen) {
            const sharing = input.available || input.state === "Selecting screen"
            return [{ label: sharing ? "Stop sharing" : "Choose screen or window…",
                      enabled: sharing || studio.screenCaptureAvailable,
                      run: () => sharing ? studio.stopScreenInput(slot) : studio.shareScreenInput(slot) }, rename]
        }
        const actions = [
            { label: "Change source…", enabled: !input.replacing, run: () => window.openSourceEditor(input.id) },
            rename,
            { label: "Manage in library…", enabled: true, run: () => {
                window.chooseMedia(slot)
                window.showLibrary = true
            }}
        ]
        if (!input.image && !input.web && !input.network) {
            const playing = input.state === "Playing"
            actions.push({ label: (playing ? "Pause " : "Play ") + (input.audioOnly ? "audio" : "video"), enabled: input.available,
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

    function editInput(slot: int, anchor: Item) {
        const first = inputActions(slot)[0]
        if (first && first.enabled && !studio.mediaInputs.some(input => input.slot === slot && input.screen))
            first.run()
        else
            openInputActions(slot, anchor)
    }

    function openSourceEditor(id: string) {
        changeSourceDialog.inputId = id
        changeSourceDialog.open()
    }

    function openSceneLayouts(index: int) {
        studio.editScene(index)
        if (!studio.sceneEditable)
            return
        sceneLayouts.sceneSlot = studio.sceneEditorSlot
        sceneLayouts.open()
        sceneLayouts.chooseSources()
    }

    readonly property var layerSources: sceneInputs.map((name, slot) => ({ name, slot }))
        .filter(input => input.slot === 1 || studio.enabledBuiltInInputs.includes(input.slot))
        .concat(studio.mediaInputs.filter(input => input.loaded && !input.audioOnly), studio.nestedSceneSources)
    function inputLabel(slot: int): string {
        if (slot >= 0 && slot < sceneInputs.length)
            return sceneInputs[slot]
        const item = studio.sceneCatalog.concat(studio.mediaInputs).find(input => input.slot === slot)
        return item ? item.name : "Unavailable"
    }
    property bool closing: false
    Binding {
        target: remoteControl
        property: "locked"
        value: window.closing || sceneInspector.visible || sceneLayouts.visible || keyboardDialog.visible
    }
    property string outputDisplayName: ""
    readonly property var displays: Qt.application.screens
    readonly property var displayNames: Array.from(displays, display => display.name)
    readonly property bool programRecording: studio.recordState !== "Idle" && studio.recordState !== "Error"
    readonly property bool backupRecording: studio.backupRecordState !== "Idle" && studio.backupRecordState !== "Error"
    readonly property bool isoRecording: studio.isolatedRecordings.length > 0
    readonly property int activeStreams: studio.activeRtmpDestinations + studio.activeSrtDestinations
                                         + (studio.ndiOutputState.length ? 1 : 0)
    readonly property var outputStates: {
        const states = [
            { name: "REC A", state: studio.recordState },
            { name: "REC B", state: studio.backupRecordState },
            { name: "ISO", state: studio.isoState },
            { name: "RTMP 1", state: studio.streamState }
        ]
        studio.rtmpDestinations.forEach((route, index) => {
            if (index > 0 && (route.active || route.state === "Error"))
                states.push({ name: "RTMP " + (index + 1), state: route.state })
        })
        studio.srtDestinations.forEach((route, index) => {
            if (route.state !== "Idle")
                states.push({ name: "SRT " + (index + 1), state: route.state })
        })
        if (studio.ndiOutputState.length)
            states.push({ name: "NDI", state: studio.ndiOutputState })
        return states
    }

    onClosing: function(close) {
        if (!closing && (programRecording || backupRecording || isoRecording || activeStreams > 0)) {
            close.accepted = false
            exitDialog.open()
        } else {
            programDisplay.close()
            secondaryDisplay.close()
            multiview.close()
        }
    }

    onDisplaysChanged: {
        if (programDisplay.visible && !displayNames.includes(outputDisplayName))
            programDisplay.close()
        if (secondaryDisplay.visible && !displayNames.includes(secondOutputDisplayName))
            secondaryDisplay.close()
    }
    property string secondOutputDisplayName: ""
    function updateDisplayFeeds() {
        if (!programDisplay || !secondaryDisplay) return
        studio.setProgramDisplayActive((programDisplay.visible && programDisplay.programSource) || (secondaryDisplay.visible && secondaryDisplay.programSource))
        studio.setPreviewDisplayActive((programDisplay.visible && !programDisplay.programSource) || (secondaryDisplay.visible && !secondaryDisplay.programSource))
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
    function openOutputDisplay(output: int, index: int, program: bool) {
        const target = displays[index]
        const chosen = output === 0 ? programDisplay : secondaryDisplay
        const other = output === 0 ? secondaryDisplay : programDisplay
        if (!target || (other.visible && other.screen === target)) {
            displayDialog.issue = "Choose a different monitor for each fullscreen output."
            return false
        }
        chosen.programSource = program
        chosen.screen = target
        if (output === 0) outputDisplayName = target.name
        else secondOutputDisplayName = target.name
        chosen.showFullScreen()
        updateDisplayFeeds()
        return true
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

    ToolPanel {
        id: libraryPanel
        objectName: "liveforgeMediaLibrary"
        title: "Media library"
        width: 940
        minimumWidth: 860
        height: 460

        panelContent: ColumnLayout {
            implicitHeight: 390
            spacing: 8
            RowLayout {
                Label {
                    text: "Media library"
                    color: window.ink
                    font.weight: Font.DemiBold
                }
                Item { Layout.fillWidth: true }
                Label {
                    text: window.loadedMediaCount + " of " + studio.loadedInputLimit + " loaded"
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
                        objectName: "liveforgeMediaSearch"
                        Layout.fillWidth: true
                        placeholderText: "Find a video, image or page"
                        Accessible.name: "Search media library"
                        onTextChanged: mediaList.refresh()
                    }
                    ListView {
                        id: mediaList
                        objectName: "liveforgeMediaList"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: 220
                        clip: true
                        function refresh() {
                            model = studio.mediaInputsMatching(mediaSearch.text)
                        }
                        Component.onCompleted: refresh()
                        Connections {
                            target: studio
                            function onMediaInputsChanged() { mediaList.refresh() }
                        }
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
                    Layout.preferredWidth: Math.min(470, libraryPanel.width * 0.53)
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
                        HoverHandler { id: mediaPathHover }
                        ToolTip.visible: mediaPathHover.hovered && truncated
                        ToolTip.text: mediaPath.text
                    }
                    RowLayout {
                        visible: !!window.selectedMedia && window.selectedMedia.network
                        Label { text: "Connection recovery" }
                        ComboBox {
                            Layout.fillWidth: true
                            textRole: "label"
                            valueRole: "limit"
                            model: [
                                { label: "Keep retrying", limit: -1 },
                                { label: "Manual only", limit: 0 },
                                { label: "One retry", limit: 1 },
                                { label: "Two retries", limit: 2 },
                                { label: "Three retries", limit: 3 }
                            ]
                            currentIndex: indexOfValue(window.selectedMedia ? window.selectedMedia.networkRetryLimit : -1)
                            Accessible.name: "Network input retry policy"
                            onActivated: studio.setNetworkRetryLimit(window.selectedMedia.slot, currentValue)
                        }
                        ActionButton {
                            compact: true
                            text: "Retry now"
                            enabled: !!window.selectedMedia && window.selectedMedia.canRetryNetwork
                            onClicked: studio.retryNetworkInput(window.selectedMedia.slot)
                        }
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
                                     window.selectedMedia.available : window.selectedMedia.state !== "Missing" && window.loadedMediaCount < studio.loadedInputLimit)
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
                                    text: "Close input…"
                                    onTriggered: window.requestCloseInput(window.selectedMedia.slot)
                                }
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                }
            }
        }
    }

    ToolPanel {
        id: overlayDesk
        objectName: "liveforgeOverlayDesk"
        title: "Graphics and overlays"
        width: 920
        minimumWidth: 900
        property int slot: 0
        property bool showData: false
        readonly property var channel: studio.overlayChannels[slot]
        readonly property bool dataLinked: !!channel.dataFile || !!channel.dataUrl
        readonly property var inputs: [2, 3, 4].map(slot => ({ name: window.inputLabel(slot), slot }))
            .concat(studio.mediaInputs)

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
            show()
            raise()
            requestActivate()
            loadChannel()
        }

        function prepare(): bool {
            if (dataLinked)
                return channel.ready
            return overlayKind.currentIndex === 0
                ? studio.prepareTitle(slot, overlayLayout.currentIndex, overlayName.text, overlayDetail.text)
                : studio.prepareOverlayInput(slot, overlaySource.currentValue, overlayLayout.currentIndex)
        }

        onChannelChanged: {
            if (dataLinked) {
                overlayName.text = channel.headline
                overlayDetail.text = channel.detail
            }
        }
        onVisibleChanged: if (!visible) studio.clearOverlayPreview()

        panelContent: ColumnLayout {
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
                    text: overlayDesk.dataLinked ? "Data linked" : "Data…"
                    accent: overlayDesk.showData
                    visible: overlayKind.currentIndex === 0
                    onClicked: overlayDesk.showData = !overlayDesk.showData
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
                    enabled: !overlayDesk.dataLinked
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
                    enabled: !overlayDesk.dataLinked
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
                    readOnly: overlayDesk.dataLinked
                    visible: overlayKind.currentIndex === 0
                }
                EditorField {
                    id: overlayDetail
                    Layout.fillWidth: true
                    placeholderText: "Second line"
                    Accessible.name: placeholderText
                    maximumLength: 130
                    readOnly: overlayDesk.dataLinked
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
            RowLayout {
                Layout.fillWidth: true
                visible: overlayDesk.showData && overlayKind.currentIndex === 0
                ActionButton {
                    compact: true
                    objectName: "liveforgeLinkLocalTitleData"
                    text: overlayDesk.channel.dataFile ? "Edit data file…" : "Link JSON or CSV…"
                    onClicked: overlayDataDialog.openFor(false)
                }
                ActionButton {
                    compact: true
                    text: overlayDesk.channel.dataUrl ? "Edit feed…" : "Link feed…"
                    onClicked: overlayDataDialog.openFor(true)
                }
                ActionButton {
                    compact: true
                    visible: !!overlayDesk.channel.dataUrl && !overlayDesk.channel.dataFetching
                    text: "Start feed"
                    onClicked: studio.startOverlayDataFeed(overlayDesk.slot)
                }
                ActionButton {
                    compact: true
                    visible: overlayDesk.dataLinked
                    text: "Unlink"
                    onClicked: studio.unlinkOverlayData(overlayDesk.slot)
                }
                CheckBox {
                    visible: overlayDesk.dataLinked
                    text: "Update title on air"
                    checked: overlayDesk.channel.followData
                    onToggled: studio.followOverlayDataOnAir(overlayDesk.slot, checked)
                }
                Label {
                    Layout.fillWidth: true
                    text: overlayDesk.channel.dataStatus || ""
                    color: window.dim
                    elide: Text.ElideRight
                    ToolTip.visible: dataPathHover.hovered && overlayDesk.dataLinked
                    ToolTip.text: overlayDesk.channel.dataUrl || overlayDesk.channel.dataFile || ""
                    HoverHandler { id: dataPathHover }
                }
            }
        }
    }

    Dialog {
        id: overlayDataDialog
        objectName: "liveforgeOverlayDataLink"
        parent: overlayDesk.contentItem
        anchors.centerIn: parent
        width: Math.min(540, parent.width - 24)
        title: remote ? "Link a title data feed" : "Link a title data file"
        modal: true
        property int slot: -1
        property int layoutIndex: 0
        property bool remote: false
        property bool invalid: false
        property url dataFile

        function openFor(fromNetwork: bool) {
            remote = fromNetwork
            slot = overlayDesk.slot
            layoutIndex = overlayLayout.currentIndex
            invalid = false
            dataFile = overlayDesk.channel.dataFileUrl
            overlayFeedAddress.text = overlayDesk.channel.dataUrl
            overlayFeedFormat.currentIndex = overlayDesk.channel.dataCsv ? 1 : 0
            overlayHeadlineField.text = overlayDesk.channel.dataHeadlineField
            overlayDetailField.text = overlayDesk.channel.dataDetailField
            open()
        }

        contentItem: ColumnLayout {
            RowLayout {
                Layout.fillWidth: true
                visible: !overlayDataDialog.remote
                Button {
                    text: "Choose file…"
                    onClicked: overlayDataPicker.open()
                }
                Label {
                    Layout.fillWidth: true
                    text: overlayDataDialog.dataFile.toString()
                    elide: Text.ElideMiddle
                }
            }
            TextField {
                id: overlayFeedAddress
                Layout.fillWidth: true
                visible: overlayDataDialog.remote
                placeholderText: "https://example.com/title.json"
                Accessible.name: "Title data feed address"
                maximumLength: 2048
                selectByMouse: true
                onTextEdited: overlayDataDialog.invalid = false
            }
            ComboBox {
                id: overlayFeedFormat
                visible: overlayDataDialog.remote
                Accessible.name: "Title data format"
                model: ["JSON", "CSV"]
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                Label { text: "Headline field" }
                TextField {
                    id: overlayHeadlineField
                    objectName: "liveforgeTitleHeadlineField"
                    Layout.fillWidth: true
                    maximumLength: 128
                    Accessible.name: "Headline field"
                    onTextEdited: overlayDataDialog.invalid = false
                }
                Label { text: "Detail field" }
                TextField {
                    id: overlayDetailField
                    objectName: "liveforgeTitleDetailField"
                    Layout.fillWidth: true
                    maximumLength: 128
                    placeholderText: "Leave blank to hide detail"
                    Accessible.name: "Detail field"
                    onTextEdited: overlayDataDialog.invalid = false
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: "Enter a CSV column or JSON key. Use /game/home to select a nested JSON value."
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: overlayDataDialog.remote || overlayDataDialog.invalid
                text: overlayDataDialog.invalid
                    ? (overlayDataDialog.remote ? "Check the HTTP or HTTPS address and field names."
                                                : "Check that the file contains both selected title fields.")
                    : "The project saves the feed address. Use a URL without credentials."
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    text: "Cancel"
                    onClicked: overlayDataDialog.close()
                }
                Button {
                    objectName: "liveforgeConfirmTitleDataLink"
                    text: overlayDataDialog.remote ? "Connect" : "Link file"
                    enabled: overlayHeadlineField.text.trim().length > 0 && (overlayDataDialog.remote
                        ? overlayFeedAddress.text.trim().length > 0 : overlayDataDialog.dataFile.toString().length > 0)
                    onClicked: {
                        let linked = overlayDataDialog.remote
                            ? studio.linkOverlayDataFeed(overlayDataDialog.slot, overlayDataDialog.layoutIndex,
                                overlayFeedAddress.text, overlayFeedFormat.currentIndex === 1,
                                overlayHeadlineField.text, overlayDetailField.text)
                            : studio.linkOverlayData(overlayDataDialog.slot, overlayDataDialog.layoutIndex,
                                overlayDataDialog.dataFile, overlayHeadlineField.text, overlayDetailField.text)
                        if (linked) {
                            if (overlayDesk.slot === overlayDataDialog.slot)
                                overlayDesk.loadChannel()
                            overlayDataDialog.close()
                        } else {
                            overlayDataDialog.invalid = true
                        }
                    }
                }
            }
        }
    }

    ColorDialog {
        id: inputColorDialog
        objectName: "liveforgeInputColorDialog"
        property int slot: -1
        title: slot < 0 ? "Add solid color input" : "Change input color"
        onAccepted: {
            if (slot >= 0) studio.setInputColor(slot, selectedColor)
            else {
                const added = studio.addColorInput(selectedColor)
                if (added >= 0) { window.inputGroup = 0; studio.select(added) }
            }
        }
    }

    Dialog {
        id: closeInputDialog
        objectName: "liveforgeCloseInputDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(480, window.width - 40)
        modal: true
        title: "Close input"
        property int slot: -1
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentItem: Label {
            text: 'Close “' + window.inputLabel(closeInputDialog.slot) + '”?\n\n'
                + "The input will disappear from this project. Its scene and overlay references will be removed. "
                + "If it is on Program, Program will switch to black. Media files stay on disk."
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
        }
        onAccepted: studio.closeInput(slot)
    }

    ToolPanel {
        id: aboutPanel
        objectName: "liveforgeAbout"
        title: "About LiveForge"
        width: 820
        height: 680
        property var plugins: []
        onOpened: { plugins = aboutInfo.components(); licenseChoice.model = aboutInfo.noticeNames(); licenseText.text = aboutInfo.noticeText(licenseChoice.currentIndex) }
        panelContent: ColumnLayout {
            spacing: 12
            Label { text: aboutInfo.versions(); font.pixelSize: 18; font.bold: true }
            Label { text: "Live production, switching, audio and graphics."; color: window.dim }
            ActionButton { text: "Project and source code"; onClicked: Qt.openUrlExternally("https://github.com/diegodella1/LiveForge") }
            TabBar {
                id: aboutTabs
                Layout.fillWidth: true
                TabButton { text: "Notices and licenses" }
                TabButton { text: "Installed media plugins" }
            }
            ComboBox {
                id: licenseChoice
                objectName: "liveforgeLicenseChoice"
                Layout.fillWidth: true
                visible: aboutTabs.currentIndex === 0
                Accessible.name: "License document"
                onCurrentIndexChanged: licenseText.text = aboutInfo.noticeText(currentIndex)
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 410
                visible: aboutTabs.currentIndex === 0
                clip: true
                TextArea {
                    id: licenseText
                    objectName: "liveforgeLicenseText"
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    Accessible.name: "Third-party notices"
                }
            }
            TextField {
                id: pluginSearch
                Layout.fillWidth: true
                visible: aboutTabs.currentIndex === 1
                placeholderText: "Search plugin, encoder or license…"
                Accessible.name: "Search installed media plugins"
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: 410
                visible: aboutTabs.currentIndex === 1
                clip: true
                spacing: 8
                model: aboutPanel.plugins.filter(plugin => [plugin.name, plugin.package, plugin.license, plugin.source].join(" ").toLowerCase().includes(pluginSearch.text.toLowerCase()))
                ScrollBar.vertical: ScrollBar {}
                delegate: Label {
                    required property var modelData
                    width: ListView.view.width - 16
                    text: modelData.name + " · " + modelData.version + " · " + modelData.license
                        + "\n" + modelData.package + " / " + modelData.source + "\n" + modelData.origin
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    component ToolPanel: ApplicationWindow {
        id: toolPanel
        property Item panelContent
        signal opened()
        visible: false
        modality: Qt.NonModal
        transientParent: window
        color: window.surface
        palette: window.palette
        font: window.font
        width: 800
        height: Math.min(760, Math.max(280, (panelContent ? panelContent.implicitHeight : 400) + 28))
        minimumWidth: 480
        minimumHeight: 260
        function open() { show(); raise(); requestActivate() }
        onVisibilityChanged: if (visible) opened()
        ScrollView {
            id: toolScroll
            anchors.fill: parent
            anchors.margins: 12
            contentWidth: availableWidth
            contentHeight: toolPanel.panelContent ? toolPanel.panelContent.implicitHeight : 0
            clip: true
        }
        Binding { target: toolPanel.panelContent; property: "parent"; value: toolScroll.contentItem }
        Binding { target: toolPanel.panelContent; property: "width"; value: toolScroll.availableWidth }
        Binding { target: toolPanel.panelContent; property: "height"; value: toolPanel.panelContent ? toolPanel.panelContent.implicitHeight : 0 }
        Connections { target: window; function onVisibleChanged() { if (!window.visible) toolPanel.close() } }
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
                    text: "Key"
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

    component InputButton: ToolButton {
        opacity: enabled ? 1 : 0.35
        property bool active: false
        property bool cued: false
        property string hint: ""
        implicitWidth: 26; implicitHeight: 25; padding: 1
        font.family: "Segoe UI Symbol"; font.pixelSize: 13
        Accessible.name: hint
        ToolTip.visible: hovered
        ToolTip.text: hint
        background: Rectangle {
            radius: 3
            color: parent.active ? "#315743" : parent.cued ? "#263b55" : parent.hovered ? "#35413c" : "#252d29"
            border.color: parent.active ? window.green : parent.cued ? "#91b8ec" : "#414a46"
        }
    }

    function timeLabel(ms) {
        if (ms === undefined || ms < 0) return "--:--"
        const n = Math.floor(ms / 1000)
        return (n >= 3600 ? Math.floor(n / 3600) + ":" : "") + String(Math.floor(n / 60) % 60).padStart(2, "0") + ":" + String(n % 60).padStart(2, "0")
    }
    component InputTimeline: ColumnLayout {
        id: timeline
        required property int slot
        readonly property var transport: studio.inputTransports[String(slot)] || {}
        spacing: 0
        Slider {
            id: timeSeek
            objectName: "liveforgeInputSeek" + timeline.slot
            property real requestedPosition: 0
            Layout.fillWidth: true; implicitHeight: 20
            from: 0; to: Math.max(1, timeline.transport.durationMs || 0)
            enabled: !!timeline.transport.available && timeline.transport.durationMs > 0
            Accessible.name: "Playback position"
            onMoved: { requestedPosition = value; if (!pressed && enabled) studio.seekInput(timeline.slot, Math.round(value)) }
            onPressedChanged: { if (pressed) requestedPosition = value; else if (enabled) studio.seekInput(timeline.slot, Math.round(requestedPosition)) }
            Binding { target: timeSeek; property: "value"; value: timeline.transport.positionMs || 0; when: !timeSeek.pressed; restoreMode: Binding.RestoreNone }
        }
        Label {
            Layout.fillWidth: true; horizontalAlignment: Text.AlignRight; font.pixelSize: 10; color: window.dim
            text: window.timeLabel(timeSeek.pressed ? timeSeek.value : timeline.transport.positionMs) + " / " + window.timeLabel(timeline.transport.durationMs)
        }
    }

    component SourceTile: Button {
        id: tile
        objectName: "liveforgeInputTile" + input.slot
        required property var input
        property bool editControls: true
        property bool selectable: true
        readonly property var tallyState: window.videoTally[String(input.slot)] || ({ program: false, preview: false })
        readonly property bool onProgram: input.audioOnly ? transport.playing && hasSound && !audio.muted && audio.gain > 0 : tallyState.program
        readonly property bool inPreview: input.audioOnly ? input.slot === studio.previewAudio : studio.previewAudio < 0 && tallyState.preview
        readonly property var transport: studio.inputTransports[String(input.slot)] || { available: false, playing: false, loop: false, count: 1, index: 0 }
        readonly property var audio: studio.audioSettings[String(input.slot)] || { gain: 1, muted: false, follow: true }
        readonly property int preferredOverlay: studio.inputOverlayChannels[String(input.slot)] || 0
        readonly property var liveOverlays: studio.overlayChannels.map((channel, index) => channel.liveSource === input.slot ? index + 1 : 0).filter(Boolean)
        readonly property bool hasSound: studio.audioChannels.some(channel => channel.slot === input.slot && channel.hasAudio !== false)
        readonly property bool canPreview: input.loaded === undefined || input.available
            || (input.audioOnly ? onProgram || inPreview : input.slot === studio.program
                || (studio.previewAudio < 0 && input.slot === studio.preview))
        readonly property bool canRename: input.slot >= 2
        readonly property bool pictureExpected: !input.audioOnly && input.available !== false
        readonly property string pictureId: [input.slot, input.id || "", input.path || ""].join(":")
        readonly property string kind: input.isScene ? "Scene" : input.screen ? "Screen" :
            input.audioOnly ? "Audio" : input.color ? "Color" : input.network ? "Network" : input.web ? "Browser" : input.image ? "Image" :
            input.slot === 3 || input.slot === 4 ? "Camera" : input.slot < 2 ? "Test signal" : "Video"
        readonly property string tally: (onProgram && inPreview ? "PGM / PVW" :
            onProgram ? "PROGRAM" : inPreview ? "PREVIEW" : "") + (liveOverlays.length ? " OVL " + liveOverlays.join(",") : "")
        implicitWidth: 212
        implicitHeight: editControls ? 272 : 142
        padding: 4
        focusPolicy: Qt.StrongFocus
        Accessible.name: [input.name, kind, tally, input.state].filter(text => text).join(", ")
        onPictureIdChanged: if (sourcePicture) sourcePicture.clearThumbnail()
        onPictureExpectedChanged: if (!pictureExpected && sourcePicture) sourcePicture.clearThumbnail()
        onClicked: {
            if (!selectable || !canPreview)
                return
            if (input.isScene)
                studio.editScene(input.index)
            else
                studio.select(input.slot)
        }
        onDoubleClicked: if (editControls) window.editInput(input.slot, tile)
        ToolTip.visible: hovered && !!input.error
        ToolTip.text: input.error || ""
        Keys.onPressed: event => {
            if (tile.editControls && !input.audioOnly && !event.isAutoRepeat && event.modifiers === Qt.NoModifier
                && event.key >= Qt.Key_1 && event.key <= Qt.Key_8) {
                studio.cueInputOverlay(input.slot, event.key - Qt.Key_1)
                event.accepted = true
                return
            }
            if (event.key === Qt.Key_Delete && tile.editControls) {
                window.requestCloseInput(input.slot)
                event.accepted = true
                return
            }
            if (event.key !== Qt.Key_F2 || !tile.canRename || !tile.editControls)
                return
            window.renameInput(tile.input.slot)
            event.accepted = true
        }
        TapHandler {
            enabled: tile.editControls
            acceptedButtons: Qt.RightButton
            onTapped: window.openInputActions(tile.input.slot, tile)
        }

        background: Rectangle {
            radius: 6
            color: tile.hovered ? "#252d2b" : "#1a201f"
            border.color: tile.onProgram ? window.red : tile.inPreview || tile.activeFocus ? window.green : "#414a46"
            border.width: tile.onProgram || tile.inPreview || tile.activeFocus ? 2 : 1
        }

        contentItem: ColumnLayout {
            spacing: 0
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#101216"
                clip: true
                VideoMonitor {
                    id: sourcePicture
                    objectName: "liveforgeInputThumbnail" + tile.input.slot
                    anchors.fill: parent
                    thumbnail: true
                    visible: tile.pictureExpected && hasPicture
                }
                InputButton {
                    anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 5
                    visible: tile.editControls && !tile.input.audioOnly
                    text: "⛶"; hint: "Enlarge and edit layers — " + tile.input.name
                    onClicked: window.editInputContent(tile.input.slot)
                }
                Timer {
                    interval: 250
                    repeat: true
                    running: tile.visible && tile.pictureExpected
                    triggeredOnStart: true
                    onTriggered: sourcePicture.refreshThumbnail(tile.input.slot)
                }
                Label {
                    anchors.centerIn: parent
                    width: parent.width - 16
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    visible: !sourcePicture.visible
                    text: tile.input.isScene ? "Select to preview" : (tile.input.state || "Waiting for signal")
                    font.pixelSize: 11
                    color: window.dim
                }
                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: 5
                    visible: tile.tally.length > 0
                    width: tallyLabel.implicitWidth + 12
                    height: 19
                    radius: 3
                    color: tile.onProgram || tile.liveOverlays.length ? window.red : window.green
                    Label {
                        id: tallyLabel
                        anchors.centerIn: parent
                        text: tile.tally
                        color: "#171c1a"
                        font.pixelSize: 10
                        font.bold: true
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 38
                spacing: 4
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 5
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        text: tile.input.name
                        textFormat: Text.PlainText
                        color: window.ink
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: tile.transport.stopped ? tile.kind + " · Stopped" : tile.input.replacing ? "Preparing replacement" :
                              tile.input.isScene && sourcePicture.hasPicture && !tile.inPreview && !tile.onProgram
                              ? "Scene · Last preview" : [tile.kind, tile.input.state].filter(Boolean).join(" · ")
                        color: /missing|error|unavailable|reconnecting/i.test(text) ? window.red : window.dim
                        font.pixelSize: 10
                        elide: Text.ElideRight
                    }
                }
                ToolButton {
                    id: tileSettings
                    objectName: "liveforgeTileSettings" + tile.input.slot
                    Layout.preferredWidth: 28
                    Layout.preferredHeight: 28
                    visible: tile.editControls
                    text: "⚙"
                    font.family: "Segoe UI Symbol"
                    Accessible.name: "Settings for " + tile.input.name
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: window.openInputActions(tile.input.slot, tileSettings)
                    contentItem: Label {
                        text: tileSettings.text
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        font.pixelSize: 18
                        color: window.ink
                    }
                    background: Rectangle {
                        radius: 4
                        color: tileSettings.hovered || tileSettings.activeFocus ? "#35413c" : "transparent"
                    }
                }
                ToolButton {
                    objectName: "liveforgeInputClose" + tile.input.slot
                    Layout.preferredWidth: 24
                    Layout.preferredHeight: 28
                    visible: tile.editControls
                    text: "×"
                    Accessible.name: "Close " + tile.input.name
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: window.requestCloseInput(tile.input.slot)
                }
            }
            InputTimeline { slot: tile.input.slot; visible: tile.editControls && !!tile.transport.available; Layout.fillWidth: true; Layout.preferredHeight: 34 }
            RowLayout {
                visible: tile.editControls && !tile.input.audioOnly
                Layout.fillWidth: true; Layout.preferredHeight: 28; spacing: 2
                InputButton {
                    text: "O"; Layout.preferredWidth: 22
                    objectName: "liveforgeInputOverlayPreferred" + tile.input.slot
                    hint: "Prepare overlay " + (tile.preferredOverlay + 1) + " — " + tile.input.name
                        + " · Take from the transition bar"
                    onClicked: { studio.cueInputOverlay(tile.input.slot, tile.preferredOverlay); tile.forceActiveFocus() }
                }
                Repeater {
                    model: 8
                    delegate: InputButton {
                        id: inputOverlayButton
                        required property int index
                        readonly property var channel: studio.overlayChannels[index] || ({})
                        cued: channel.ready && channel.source === tile.input.slot
                        objectName: "liveforgeInputOverlay" + tile.input.slot + "_" + index
                        Layout.fillWidth: true; Layout.preferredWidth: 20; Layout.minimumWidth: 18
                        text: String(index + 1)
                        font.bold: cued || index === tile.preferredOverlay
                        active: channel.liveSource === tile.input.slot || channel.pendingSource === tile.input.slot
                        hint: "Overlay " + (index + 1) + " — " + tile.input.name
                            + (active ? " · On air / taking" : cued ? " · Prepared" : "")
                            + (channel.previewing && cued ? " · Click to clear Preview" : " · Click to prepare in Preview")
                            + " · Take / remove from the transition bar"
                        onClicked: { studio.cueInputOverlay(tile.input.slot, index); tile.forceActiveFocus() }
                        background: Rectangle {
                            radius: 3
                            color: inputOverlayButton.active ? "#553030" : inputOverlayButton.cued ? "#263b55"
                                : inputOverlayButton.hovered ? "#35413c" : "#252d29"
                            border.color: inputOverlayButton.active ? window.red : inputOverlayButton.cued ? "#91b8ec" : "#414a46"
                        }
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: { studio.cueInputOverlay(tile.input.slot, index); tile.forceActiveFocus() }
                        }
                    }
                }
            }
            RowLayout {
                visible: tile.editControls
                Layout.fillWidth: true; Layout.preferredHeight: 27; spacing: 3
                InputButton { text: "◀|"; hint: "Previous item — " + tile.input.name; enabled: tile.transport.available && tile.transport.count > 1 && (tile.transport.index > 0 || tile.transport.loop); onClicked: studio.stepInput(tile.input.slot, -1) }
                InputButton { objectName: "liveforgeInputPlay" + tile.input.slot; text: "▶"; hint: "Play — " + tile.input.name; active: tile.transport.playing; enabled: tile.transport.available; onClicked: studio.playInput(tile.input.slot, true) }
                InputButton { objectName: "liveforgeInputPause" + tile.input.slot; text: "Ⅱ"; hint: "Pause — " + tile.input.name; enabled: tile.transport.available; onClicked: studio.playInput(tile.input.slot, false) }
                InputButton { objectName: "liveforgeInputStop" + tile.input.slot; text: "■"; hint: "Stop and return to start — " + tile.input.name; enabled: tile.transport.available; onClicked: studio.stopInput(tile.input.slot) }
                InputButton { text: "|▶"; hint: "Next item — " + tile.input.name; enabled: tile.transport.available && tile.transport.count > 1 && (tile.transport.index + 1 < tile.transport.count || tile.transport.loop); onClicked: studio.stepInput(tile.input.slot, 1) }
                InputButton { objectName: "liveforgeInputLoop" + tile.input.slot; text: "↻"; hint: "Loop — " + tile.input.name; active: tile.transport.loop; enabled: tile.transport.available; onClicked: studio.setInputLoop(tile.input.slot, !tile.transport.loop) }
                InputButton { text: "≡"; hint: "Edit playlist — " + tile.input.name; enabled: !!tile.input.sequenceKind; onClicked: { inputListPanel.slot = tile.input.slot; inputListPanel.open() } }
                Item { Layout.fillWidth: true }
            }
            RowLayout {
                visible: tile.editControls
                Layout.fillWidth: true; Layout.preferredHeight: 28; spacing: 3
                enabled: tile.hasSound
                InputButton { objectName: "liveforgeInputMute" + tile.input.slot; text: tile.audio.muted ? "M" : "♪"; hint: (tile.audio.muted ? "Unmute — " : "Mute — ") + tile.input.name; active: tile.audio.muted; onClicked: studio.configureInputAudio(tile.input.slot, tile.audio.gain, !tile.audio.muted, tile.audio.follow) }
                InputButton { text: "−"; hint: "Lower volume — " + tile.input.name; onClicked: studio.configureInputAudio(tile.input.slot, tile.audio.gain - 0.05, tile.audio.muted, tile.audio.follow) }
                Slider { Layout.fillWidth: true; Layout.minimumWidth: 20; implicitHeight: 24; from: 0; to: 1; value: tile.audio.gain; Accessible.name: "Volume — " + tile.input.name; onMoved: studio.configureInputAudio(tile.input.slot, value, tile.audio.muted, tile.audio.follow) }
                InputButton { text: "+"; hint: "Raise volume — " + tile.input.name; onClicked: studio.configureInputAudio(tile.input.slot, tile.audio.gain + 0.05, tile.audio.muted, tile.audio.follow) }
                Label { Layout.preferredWidth: 31; font.pixelSize: 10; text: tile.hasSound ? Math.round(tile.audio.gain * 100) + "%" : "—"; color: window.dim }
            }
        }
    }

    component SafeAreaGuides: Item {
        Rectangle {
            objectName: "liveforgeActionSafeBounds"
            anchors.centerIn: parent
            width: Math.round(parent.width * 0.90)
            height: Math.round(parent.height * 0.90)
            color: "transparent"
            border.color: "#bfffffff"
        }
        Rectangle {
            objectName: "liveforgeTitleSafeBounds"
            anchors.centerIn: parent
            width: Math.round(parent.width * 0.80)
            height: Math.round(parent.height * 0.80)
            color: "transparent"
            border.color: "#d9ffdb80"
        }
    }

    component SafeAreaSwitch: CheckBox {
        text: "Safe areas"
        Accessible.description: "Show action bounds at 90% and title bounds at 80% of the picture."
        ToolTip.visible: hovered
        ToolTip.text: Accessible.description
    }

    component MonitorCard: Rectangle {
        id: card
        required property bool program
        property bool editControls: true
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
                          !card.program && studio.previewAudio >= 0 ? "Audio ready: " + window.inputLabel(studio.previewAudio) :
                          window.inputLabel(card.program ? studio.program : studio.preview)
                    textFormat: Text.PlainText
                    color: window.ink
                    font.weight: Font.DemiBold
                    font.pixelSize: 16
                }
                ActionButton {
                    compact: true
                    visible: card.editControls && !card.program && window.previewSceneIndex >= 0
                    enabled: studio.canEditScene(studio.preview)
                    text: "Layouts…"
                    onClicked: window.openSceneLayouts(studio.sceneCatalog[window.previewSceneIndex].index)
                }
                ActionButton {
                    compact: true
                    visible: card.editControls && !card.program && window.previewSceneIndex >= 0 && !sceneInspector.visible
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
                    active: card.editControls && !card.program && sceneInspector.visible && studio.sceneEditable
                            && studio.preview === studio.sceneEditorSlot
                    sourceComponent: Item {
                        Item {
                            anchors.centerIn: parent
                            width: Math.min(parent.width, parent.height * 16 / 9)
                            height: width * 9 / 16
                            enabled: studio.sceneEditable
                            SafeAreaGuides {
                                anchors.fill: parent
                                visible: sceneInspector.showSafeAreas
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
        anchors.margins: window.height < 760 ? 10 : 18
        spacing: window.height < 760 ? 8 : 10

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
            LevelMeter {
                Layout.preferredWidth: 54
                value: studio.peak
                Accessible.name: "Master peak"
            }
            ActionButton {
                compact: true
                text: studio.monitorState === "Listening" || studio.monitorState === "Starting"
                      ? (studio.monitorAuxiliary ? "Audio · " + studio.audioBusNames[-studio.monitorSource - 2] : studio.monitorAfterFader ? "Audio · AFL" : "Audio · PFL") :
                      studio.microphoneState === "Live" ? "Audio · Mic live" :
                      studio.microphoneState === "Starting" ? "Audio · Starting" : "Audio…"
                accent: studio.microphoneState === "Live"
                onClicked: micDialog.open()
            }
            ActionButton {
                compact: true
                text: "Project"
                onClicked: projectMenu.open()
                DeskMenu {
                    id: projectMenu
                    InputChoice { text: "Open…"; onTriggered: openProjectDialog.open() }
                    InputChoice { text: "Open portable copy…"; onTriggered: openPortableProjectDialog.open() }
                    InputChoice { text: "Save"; onTriggered: window.saveProject() }
                    InputChoice { text: "Save as…"; onTriggered: saveProjectDialog.open() }
                    InputChoice {
                        text: "Export portable copy…"
                        onTriggered: {
                            portableProjectDialog.assets = studio.portableProjectAssets()
                            portableProjectDialog.selected = portableProjectDialog.assets.slice()
                            portableProjectDialog.open()
                        }
                    }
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
                        text: multiview.visible ? "Close Multiview" : "Multiview…"
                        onTriggered: multiview.visible ? multiview.close() : multiview.show()
                    }
                    InputChoice {
                        text: programDisplay.visible ? "Close fullscreen output 1" : "Fullscreen output 1..."
                        onTriggered: {
                            if (programDisplay.visible)
                                programDisplay.close()
                            else {
                                displayChoice.currentIndex = Math.max(0, Array.from(window.displays).findIndex(
                                    display => display.name !== window.screen.name))
                                displayDialog.output = 0
                                displayFeed.currentIndex = programDisplay.programSource ? 0 : 1
                                displayDialog.open()
                            }
                        }
                    }
                    InputChoice {
                        text: secondaryDisplay.visible ? "Close fullscreen output 2" : "Fullscreen output 2..."
                        onTriggered: {
                            if (secondaryDisplay.visible) secondaryDisplay.close()
                            else {
                                displayDialog.output = 1
                                displayFeed.currentIndex = secondaryDisplay.programSource ? 0 : 1
                                displayChoice.currentIndex = Math.max(0, Array.from(window.displays).findIndex(display => !programDisplay.visible || display !== programDisplay.screen))
                                displayDialog.open()
                            }
                        }
                    }
                    InputChoice {
                        text: studio.deckLinkOutputState.length ? "Stop DeckLink output" : "DeckLink output…"
                        onTriggered: studio.deckLinkOutputState.length ? studio.stopDeckLinkOutput() : deckLinkDialog.open()
                    }
                    InputChoice {
                        visible: studio.virtualCameraAvailable
                        text: studio.virtualCameraActive ? "Stop virtual camera" : "Start virtual camera"
                        onTriggered: studio.virtualCameraActive ? studio.stopVirtualCamera() : studio.startVirtualCamera()
                    }
                    InputChoice {
                        text: "Camera assignments…"
                        onTriggered: window.openCameras(studio.preview === 4 ? 1 : 0)
                    }
                    InputChoice { text: "Camera PTZ…"; onTriggered: ptzDialog.open() }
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
                    InputChoice { text: "Video scopes…"; onTriggered: lumaScope.open() }
                    InputChoice {
                        text: remoteControl.running ? "Remote control · On" : "Remote control…"
                        onTriggered: remoteDialog.open()
                    }
                    InputChoice { text: "Keyboard shortcuts…"; onTriggered: keyboardDialog.open() }
                    InputChoice { text: "Import studio profile…"; onTriggered: importStudioProfile.open() }
                    InputChoice { text: "Export studio profile…"; onTriggered: exportStudioProfile.open() }
                    InputChoice { text: "System check…"; onTriggered: systemCheckDialog.open() }
                    InputChoice { text: "Prepare production…"; onTriggered: productionCheck.open() }
                    MenuSeparator {}
                    InputChoice { text: "About LiveForge…"; objectName: "liveforgeAboutAction"; onTriggered: aboutPanel.open() }
                }
            }
        }

        RowLayout {
            id: monitorRow
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 10
            MonitorCard { program: false }

            Rectangle {
                id: transitionDock
                objectName: "liveforgeTransitionDock"
                Layout.preferredWidth: 114
                Layout.fillHeight: true
                Layout.minimumHeight: 320
                color: window.surface
                border.color: window.edge
                radius: 8

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 5

                    Label {
                        Layout.fillWidth: true
                        text: "Transition"
                        horizontalAlignment: Text.AlignHCenter
                        color: window.dim
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                    }
                    ActionButton {
                        objectName: "liveforgeTransitionCut"
                        Layout.fillWidth: true
                        compact: true
                        text: "Cut"
                        accent: true
                        enabled: window.canTake
                        onClicked: studio.take()
                        ToolTip.visible: hovered
                        ToolTip.text: keyboardBindings.actions[0].display
                            ? "Cut to Preview · " + keyboardBindings.actions[0].display : "Cut to Preview"
                    }
                    ActionButton {
                        objectName: "liveforgeTransitionFade"
                        Layout.fillWidth: true
                        compact: true
                        text: studio.transitionStyle.charAt(0).toUpperCase() + studio.transitionStyle.slice(1)
                        Accessible.description: studio.fadeMilliseconds + " milliseconds"
                        enabled: window.canTake && (studio.transitionStyle !== "stinger" || studio.stinger.ready)
                        onClicked: studio.take(studio.fadeMilliseconds)
                        ToolTip.visible: hovered
                        ToolTip.text: studio.fadeMilliseconds + " ms"
                            + (keyboardBindings.actions[1].display ? " · " + keyboardBindings.actions[1].display : "")
                    }
                    ToolButton {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 26
                        text: studio.fadeMilliseconds + " ms"
                        Accessible.name: "Fade duration"
                        onClicked: transitionDialog.open()
                        contentItem: Label {
                            text: parent.text
                            color: window.dim
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            font.pixelSize: 11
                        }
                        background: Rectangle {
                            radius: 4
                            color: parent.hovered || parent.activeFocus ? window.edge : "transparent"
                        }
                    }
                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: window.edge }
                    Label {
                        Layout.fillWidth: true
                        text: "T-bar"
                        horizontalAlignment: Text.AlignHCenter
                        color: window.dim
                        font.pixelSize: 11
                    }
                    Slider {
                        id: manualSlider
                        objectName: "liveforgeTransitionTbar"
                        Layout.fillHeight: true
                        Layout.minimumHeight: 48
                        Layout.preferredHeight: 88
                        Layout.maximumHeight: 160
                        Layout.alignment: Qt.AlignHCenter
                        orientation: Qt.Vertical
                        from: 0
                        to: 1
                        value: 0
                        enabled: !studio.playlistRunning && (studio.previewAudio >= 0 || studio.preview !== studio.program || value > 0)
                        Accessible.name: "Manual transition"
                        onMoved: studio.moveTBar(value)
                        Connections {
                            target: studio
                            function onSelectionChanged() {
                                if (!studio.transitioning)
                                    manualSlider.value = 0
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                    Label {
                        Layout.fillWidth: true
                        text: "Overlays"
                        horizontalAlignment: Text.AlignHCenter
                        color: window.dim
                        font.pixelSize: 11
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 4
                        columnSpacing: 2
                        rowSpacing: 2
                        Repeater {
                            model: studio.overlayChannels.length
                            delegate: ActionButton {
                                required property int index
                                readonly property var channel: studio.overlayChannels[index]
                                readonly property string stateLabel: channel.pending ? "Taking"
                                    : channel.live ? (channel.edited ? "On air · Replacement ready" : "On air")
                                    : channel.previewing ? "In Preview" : channel.ready ? "Ready" : "Empty"
                                objectName: "liveforgeOverlayTake" + index
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredHeight: 24
                                compact: true
                                leftPadding: 0
                                rightPadding: 0
                                text: String(index + 1)
                                live: !!channel.live
                                accent: !!channel.ready && (!channel.live || channel.edited)
                                enabled: !!(channel.ready || channel.pending || channel.live)
                                Accessible.name: "Overlay " + text
                                Accessible.description: ToolTip.text
                                ToolTip.visible: hovered
                                ToolTip.text: stateLabel
                                    + (channel.liveName ? " · Live: " + channel.liveName : "")
                                    + (channel.name && (!channel.live || channel.edited) ? " · Cue: " + channel.name : "")
                                onClicked: studio.toggleOverlayChannel(index)
                                Rectangle {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    anchors.bottom: parent.bottom
                                    anchors.bottomMargin: 3
                                    width: 10
                                    height: 2
                                    radius: 1
                                    visible: channel.pending || channel.ready || channel.live
                                    color: channel.pending ? "#e5b45f" : channel.live ? window.red
                                        : channel.previewing ? "#315743" : window.dim
                                }
                            }
                        }
                    }
                    ActionButton {
                        objectName: "liveforgeTransitionBlackout"
                        Layout.fillWidth: true
                        compact: true
                        leftPadding: 4
                        rightPadding: 4
                        text: studio.blackedOut ? "Restore" : "Fade to black"
                        live: studio.blackedOut
                        Accessible.description: studio.blackedOut ? "Restore Program" : "Fade Program to black"
                        onClicked: studio.toggleBlackout()
                    }
                }
            }

            MonitorCard { program: true }
        }


        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 314
            Layout.minimumHeight: 160
            visible: true
            color: window.surface
            border.color: window.edge
            radius: 10

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 6
                RowLayout {
                    Layout.preferredHeight: 34
                    TabBar {
                        id: inputTabs
                        objectName: "liveforgeInputTabs"
                        Layout.maximumWidth: 488
                        Layout.fillWidth: true
                        currentIndex: window.inputGroup
                        onCurrentIndexChanged: if (currentIndex >= 0) window.inputGroup = currentIndex
                        Accessible.name: "Input groups"
                        Repeater {
                            model: window.inputGroups
                            delegate: LayerTab {
                                required property var modelData
                                text: modelData.name
                            }
                        }
                    }
                    Item { Layout.fillWidth: true }
                }
                GridView {
                    id: sourceGrid
                    objectName: "liveforgeInputGrid"
                    visible: window.visibleInputs.length > 0
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    readonly property int columns: Math.max(1, Math.floor((width - 12) / 219))
                    cellWidth: Math.floor((width - 12) / columns)
                    cellHeight: Math.max(216, Math.min(279, height))
                    flow: GridView.FlowLeftToRight
                    flickableDirection: Flickable.VerticalFlick
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    cacheBuffer: cellHeight
                    model: window.visibleInputs.length
                    currentIndex: window.visibleInputs.findIndex(input => input.slot === (studio.previewAudio >= 0 ? studio.previewAudio : studio.preview))
                    keyNavigationEnabled: false
                    function revealSelection() {
                        if (currentIndex >= 0) positionViewAtIndex(currentIndex,
                            height < cellHeight ? GridView.End : GridView.Contain)
                    }
                    onCurrentIndexChanged: Qt.callLater(revealSelection)
                    onWidthChanged: Qt.callLater(revealSelection)
                    onHeightChanged: Qt.callLater(revealSelection)
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    delegate: SourceTile {
                        required property int index
                        input: window.visibleInputs[index] || { slot: -1, name: "" }
                        width: sourceGrid.cellWidth - 7
                        height: sourceGrid.cellHeight - 7
                    }
                }
                Label {
                    visible: window.visibleInputs.length === 0
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: window.dim
                    text: "No inputs in this group"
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
                        text: "Solid color…"
                        objectName: "liveforgeAddColorInput"
                        onTriggered: { inputColorDialog.slot = -1; inputColorDialog.selectedColor = "#000000"; inputColorDialog.open() }
                    }
                    InputChoice { text: "Black"; enabled: !studio.enabledBuiltInInputs.includes(1); onTriggered: { studio.addBuiltInInput(1); studio.select(1) } }
                    InputChoice { text: "Color bars"; enabled: !studio.enabledBuiltInInputs.includes(0); onTriggered: { studio.addBuiltInInput(0); studio.select(0) } }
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
                        text: "Audio files…"
                        onTriggered: { inputBankFiles.kind = "Audio"; inputBankFiles.open() }
                    }
                    InputChoice {
                        text: "Audio device…"
                        onTriggered: audioCaptureDialog.open()
                    }
                    InputChoice { text: "Image list…"; onTriggered: { inputSequenceFiles.appendSlot = -1; inputSequenceFiles.kind = "images"; inputSequenceFiles.open() } }
                    InputChoice { text: "Audio playlist…"; onTriggered: { inputSequenceFiles.appendSlot = -1; inputSequenceFiles.kind = "audio"; inputSequenceFiles.open() } }
                    InputChoice { text: "Video playlist…"; onTriggered: { inputSequenceFiles.appendSlot = -1; inputSequenceFiles.kind = "video"; inputSequenceFiles.open() } }
                    InputChoice {
                        text: "Images…"
                        onTriggered: { inputBankFiles.kind = "Image"; inputBankFiles.open() }
                    }
                    InputChoice {
                        text: "PDF document…"
                        enabled: studio.pdfAvailable
                        onTriggered: { inputBankFiles.kind = "PDF"; inputBankFiles.open() }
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
                onClicked: window.showLibrary ? libraryPanel.close() : libraryPanel.open()
            }
            Item { Layout.fillWidth: true }
            ActionButton {
                compact: true
                objectName: "liveforgeGraphicsButton"
                readonly property int liveCount: studio.overlayChannels.filter(channel => channel.live).length
                    + (studio.overlayState === "Graphic on air" ? 1 : 0)
                    + (studio.telestratorLive ? 1 : 0)
                text: liveCount ? "Graphics · " + liveCount + " live" : "Graphics"
                live: liveCount > 0
                onClicked: graphicsMenu.open()
                DeskMenu {
                    id: graphicsMenu
                    objectName: "liveforgeGraphicsMenu"
                    y: -height - 6
                    InputChoice { text: "Overlay channels…"; onTriggered: overlayDesk.open() }
                    InputChoice {
                        text: "Moderate public comments…"
                        onTriggered: { commentDesk.show(); commentDesk.requestActivate() }
                    }
                    InputChoice {
                        objectName: "liveforgeTelestratorAction"
                        text: "Telestrator…"
                        onTriggered: { telestratorDesk.show(); telestratorDesk.requestActivate() }
                    }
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
                    InputChoice { text: "Segment limits…"; onTriggered: recordingSegmentDialog.open() }
                    InputChoice { text: "Check storage…"; onTriggered: recordingStorageDialog.open() }
                }
            }
            ActionButton {
                compact: true
                text: window.activeStreams > 1 ? "Stream · " + window.activeStreams : "Stream…"
                live: window.activeStreams > 0
                onClicked: streamMenu.open()
                DeskMenu {
                    id: streamMenu
                    y: -height - 6
                    InputChoice { text: "Streaming settings and status…"; onTriggered: streamDialog.open() }
                    InputChoice { text: "Internal routes…"; onTriggered: internalRoutePanel.open() }
                    InputChoice {
                        text: !studio.streaming ? "Start RTMP…" : studio.streamRetryCount > 0
                              && studio.streamState !== "Sending" ? "Cancel RTMP 1 retry" : "Stop RTMP 1"
                        onTriggered: studio.streaming ? studio.stopStreaming() : streamDialog.open()
                    }
                    InputChoice {
                        text: "SRT outputs…"
                        enabled: studio.srtAvailable
                        onTriggered: srtDialog.open()
                    }
                    InputChoice {
                        visible: studio.ndiOutputAvailable
                        text: studio.ndiOutputState.length ? "Stop NDI output" : "NDI output…"
                        onTriggered: studio.ndiOutputState.length ? studio.stopNdiOutput() : ndiOutputDialog.open()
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
                           modelData.state === "Recording" || modelData.state === "Sending" || modelData.state === "On"
                           ? window.green : window.dim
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
        id: multiview
        objectName: "liveforgeMultiview"
        title: "LiveForge Multiview"
        width: 1080
        height: 760
        minimumWidth: 640
        minimumHeight: 460
        visible: false
        color: window.color
        palette: window.palette
        property bool assigningSources: false
        readonly property var sourceOptions: [{ key: "", name: "Empty" }].concat(
            window.switcherSources.map(input => ({key: window.sourceKey(input), name: input.name})))
        readonly property var cellKeys: studio.multiviewSources.length ? studio.multiviewSources :
                                                                         window.switcherSources.map(window.sourceKey)

        function assignSource(index: int, key: string) {
            if (index < 0 || index >= cellKeys.length)
                return
            const keys = Array.from(cellKeys)
            keys[index] = key
            studio.multiviewSources = keys
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 14
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                Label { text: "Multiview"; color: window.ink; font.pixelSize: 20; font.bold: true }
                Item { Layout.fillWidth: true }
                ComboBox {
                    id: multiviewMode
                    model: ["Monitors + inputs", "Inputs only"]
                    Accessible.name: "Multiview contents"
                }
                ComboBox {
                    id: multiviewColumns
                    model: ["3 columns", "4 columns", "5 columns"]
                    currentIndex: 1
                    Accessible.name: "Multiview columns"
                }
                ActionButton {
                    compact: true
                    text: multiview.assigningSources ? "Done" : "Assign inputs"
                    accent: multiview.assigningSources
                    onClicked: multiview.assigningSources = !multiview.assigningSources
                }
                ActionButton {
                    compact: true
                    text: "Reset"
                    visible: multiview.assigningSources && studio.multiviewSources.length > 0
                    onClicked: studio.multiviewSources = []
                }
                ActionButton {
                    compact: true
                    text: multiview.visibility === Window.FullScreen ? "Windowed" : "Fullscreen"
                    onClicked: multiview.visibility === Window.FullScreen ? multiview.showNormal() : multiview.showFullScreen()
                }
            }

            RowLayout {
                visible: multiviewMode.currentIndex === 0
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(320, multiview.height * 0.37)
                spacing: 10
                MonitorCard { program: false; editControls: false }
                MonitorCard { program: true; editControls: false }
            }

            ScrollView {
                id: multiviewScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                contentHeight: multiviewGrid.implicitHeight
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                Grid {
                    id: multiviewGrid
                    width: multiviewScroll.availableWidth
                    columns: multiviewColumns.currentIndex + 3
                    spacing: 8

                    Repeater {
                        model: multiview.visible ? multiview.cellKeys.length : 0
                        delegate: SourceTile {
                            id: multiviewTile
                            required property int index
                            readonly property string key: multiview.cellKeys[index] || ""
                            input: window.switcherSources.find(entry => window.sourceKey(entry) === key) ||
                                   {slot: -1, name: key ? "Unavailable" : "Empty",
                                    available: false, state: key ? "Source unavailable" : "Empty cell"}
                            editControls: false
                            selectable: !multiview.assigningSources && input.slot >= 0
                            width: Math.floor((multiviewGrid.width -
                                (multiviewGrid.columns - 1) * multiviewGrid.spacing) / multiviewGrid.columns)
                            height: width * 9 / 16 + 44
                            ComboBox {
                                visible: multiview.assigningSources
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.margins: 4
                                model: multiview.sourceOptions
                                textRole: "name"
                                valueRole: "key"
                                currentIndex: Math.max(0, multiview.sourceOptions.findIndex(option => option.key === multiviewTile.key))
                                Accessible.name: "Source for cell " + (multiviewTile.index + 1)
                                onActivated: multiview.assignSource(multiviewTile.index, currentValue)
                            }
                        }
                    }
                }
            }
        }
        Shortcut {
            sequence: "Escape"
            onActivated: multiview.visibility === Window.FullScreen ? multiview.showNormal() : multiview.close()
        }
    }

    Window {
        id: telestratorDesk
        objectName: "liveforgeTelestrator"
        title: "Telestrator · Program"
        visible: false
        modality: Qt.NonModal
        transientParent: window
        width: 740
        height: 490
        minimumWidth: 620
        minimumHeight: 340
        color: window.surface
        onVisibleChanged: if (!visible) studio.setTelestratorLive(false)

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                ActionButton {
                    text: studio.telestratorLive ? "Hide drawing" : "Take drawing"
                    live: studio.telestratorLive
                    onClicked: studio.setTelestratorLive(!studio.telestratorLive)
                }
                ComboBox {
                    id: telestratorColor
                    Accessible.name: "Stroke color"
                    textRole: "name"
                    valueRole: "color"
                    enabled: !telestratorEraser.checked
                    model: [
                        { name: "Red", color: "#ff4040" },
                        { name: "Yellow", color: "#ffe12b" },
                        { name: "Green", color: "#45eb72" },
                        { name: "Blue", color: "#45a3ff" },
                        { name: "White", color: "#ffffff" }
                    ]
                }
                SpinBox {
                    id: telestratorThickness
                    Accessible.name: "Stroke width in Program pixels"
                    from: 2
                    to: 80
                    stepSize: 2
                    value: 18
                    editable: true
                }
                ActionButton {
                    id: telestratorEraser
                    text: "Eraser"
                    checkable: true
                    accent: checked
                }
                ActionButton { text: "Clear drawing"; onClicked: studio.clearTelestrator() }
                Item { Layout.fillWidth: true }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#101216"
                Item {
                    anchors.centerIn: parent
                    width: Math.min(parent.width, parent.height * 16 / 9)
                    height: width * 9 / 16
                    VideoMonitor { anchors.fill: parent; program: true; objectName: "liveforgeDrawingProgram" }
                    MouseArea {
                        anchors.fill: parent
                        enabled: studio.telestratorLive
                        cursorShape: Qt.CrossCursor
                        property point lastPoint
                        function draw(x: real, y: real, start: bool) {
                            const point = Qt.point(x / width, y / height)
                            studio.drawTelestratorStroke(start ? point : lastPoint, point,
                                                        telestratorThickness.value,
                                                        telestratorColor.currentValue, telestratorEraser.checked)
                            lastPoint = point
                        }
                        onPressed: mouse => draw(mouse.x, mouse.y, true)
                        onPositionChanged: mouse => { if (pressed) draw(mouse.x, mouse.y, false) }
                    }
                }
            }
        }
    }

    Window {
        id: programDisplay
        title: "LiveForge Output 1 — " + (programSource ? "Program" : "Preview")
        property bool programSource: true
        onProgramSourceChanged: window.updateDisplayFeeds()
        objectName: "liveforgeProgramDisplay"
        transientParent: null
        visible: false
        color: "black"
        flags: Qt.Window | Qt.FramelessWindowHint
        onVisibleChanged: window.updateDisplayFeeds()
        VideoMonitor {
            anchors.fill: parent
            program: programDisplay.programSource
            fullResolution: true
        }
        Shortcut {
            sequence: "Escape"
            onActivated: programDisplay.close()
        }
        onClosing: window.outputDisplayName = ""
    }

    Window {
        id: secondaryDisplay
        objectName: "liveforgeSecondaryDisplay"
        title: "LiveForge Output 2 — " + (programSource ? "Program" : "Preview")
        property bool programSource: false
        onProgramSourceChanged: window.updateDisplayFeeds()
        transientParent: null; visible: false; color: "black"
        flags: Qt.Window | Qt.FramelessWindowHint
        onVisibleChanged: window.updateDisplayFeeds()
        VideoMonitor { anchors.fill: parent; program: secondaryDisplay.programSource; fullResolution: true }
        Shortcut { sequence: "Escape"; onActivated: secondaryDisplay.close() }
        onClosing: window.secondOutputDisplayName = ""
    }

    Dialog {
        id: displayDialog
        anchors.centerIn: parent
        width: 400
        title: "Fullscreen output " + (output + 1)
        property int output: 0
        property string issue: ""
        standardButtons: Dialog.Cancel
        onOpened: issue = ""
        contentItem: ColumnLayout {
            Label { text: "Choose a feed and monitor. Press Esc on its window to close."; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            ComboBox { id: displayFeed; model: ["Program", "Preview"]; Layout.fillWidth: true; Accessible.name: "Fullscreen video feed" }
            ComboBox {
                id: displayChoice
                Layout.fillWidth: true
                model: window.displayNames
                Accessible.name: "Fullscreen output monitor"
            }
            Label { text: displayDialog.issue; visible: !!text; color: window.red; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            ActionButton { text: "Open output"; onClicked: { if (window.openOutputDisplay(displayDialog.output, displayChoice.currentIndex, displayFeed.currentIndex === 0)) displayDialog.close() } }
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
                enabled: !keyboardDialog.visible && !scheduledStart.visible && !playlistTrim.visible && !sceneLayouts.visible
                         && modelData.sequence !== "" && canRun()
                function canRun(): bool {
                    switch (modelData.id) {
                    case "cut": return window.canTake
                    case "fade": return window.canTake && (studio.transitionStyle !== "stinger" || studio.stinger.ready)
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
    Dialog {
        id: portableProjectDialog
        anchors.centerIn: parent
        title: "Export portable project"
        width: Math.min(620, window.width - 48)
        modal: true
        property var assets: []
        property var selected: []
        standardButtons: Dialog.Ok | Dialog.Cancel
        Component.onCompleted: standardButton(Dialog.Ok).text = "Choose destination…"
        onAccepted: {
            portableProjectFolder.assets = selected.slice()
            portableProjectFolder.open()
        }
        contentItem: ColumnLayout {
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: portableProjectDialog.assets.length
                    ? "Choose the local files to include. Remote sources are left unconfigured."
                    : "The project has no local files to copy. Remote sources are left unconfigured."
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(280, portableProjectDialog.assets.length * 34)
                clip: true
                model: portableProjectDialog.assets
                ScrollBar.vertical: ScrollBar {}
                delegate: CheckBox {
                    id: portableAsset
                    required property string modelData
                    width: ListView.view.width
                    height: 34
                    text: modelData.split("/").pop()
                    checked: portableProjectDialog.selected.includes(modelData)
                    ToolTip.text: modelData
                    ToolTip.visible: hovered
                    onToggled: portableProjectDialog.selected = checked
                        ? portableProjectDialog.selected.concat([modelData])
                        : portableProjectDialog.selected.filter(path => path !== modelData)
                }
            }
        }
    }
    FolderDialog {
        id: openPortableProjectDialog
        title: "Open a LiveForge portable project folder"
        onAccepted: {
            const folder = selectedFolder
            window.replaceProject(() => studio.openPortableProject(folder))
        }
    }
    FileDialog {
        id: importStudioProfile
        title: "Import camera, audio monitor and shortcut settings"
        nameFilters: ["LiveForge studio profile (*.lfprofile)"]
        onAccepted: {
            const result = keyboardBindings.readStudioProfile(selectedFile)
            studioProfileResult.message = result || "Studio profile imported."
            studioProfileResult.open()
        }
    }
    FileDialog {
        id: exportStudioProfile
        title: "Export camera, audio monitor and shortcut settings"
        fileMode: FileDialog.SaveFile
        nameFilters: ["LiveForge studio profile (*.lfprofile)"]
        defaultSuffix: "lfprofile"
        onAccepted: {
            const result = keyboardBindings.writeStudioProfile(selectedFile)
            studioProfileResult.message = result || "Studio profile saved."
            studioProfileResult.open()
        }
    }
    Dialog {
        id: studioProfileResult
        anchors.centerIn: parent
        width: Math.min(560, window.width - 48)
        title: "Studio profile"
        modal: true
        standardButtons: Dialog.Close
        property string message: ""
        contentItem: Label {
            text: studioProfileResult.message
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
        }
    }
    FolderDialog {
        id: portableProjectFolder
        title: "Choose the parent folder for the portable project"
        property var assets: []
        onAccepted: studio.exportPortableProject(selectedFolder, assets)
    }
    FileDialog {
        id: clipDialog
        title: "Open a local clip"
        nameFilters: window.videoFileFilters
        onAccepted: { studio.loadClip(selectedFile); studio.select(2) }
    }
    Dialog {
        id: transitionDialog
        anchors.centerIn: parent
        width: 560
        title: "Transitions"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            fadeTime.value = studio.fadeMilliseconds
            fadeAudio.checked = studio.blackoutAudio
            transitionStyleChoice.currentIndex = ["fade", "merge", "stinger", "slide", "zoom", "fly", "wipe"].indexOf(studio.transitionStyle)
            transitionDirectionChoice.currentIndex = ["left", "right", "up", "down"].indexOf(studio.transitionDirection)
            stingerCut.value = studio.stinger.cutMs
            stingerGain.value = studio.stinger.volume
        }
        onAccepted: {
            studio.configureTransitions(fadeTime.value, fadeAudio.checked)
            studio.transitionStyle = ["fade", "merge", "stinger", "slide", "zoom", "fly", "wipe"][transitionStyleChoice.currentIndex]
            studio.transitionDirection = ["left", "right", "up", "down"][transitionDirectionChoice.currentIndex]
        }
        contentItem: ColumnLayout {
            Label { text: "Automatic transition" }
            ComboBox { id: transitionStyleChoice; Layout.fillWidth: true; model: ["Fade", "Merge matching scene layers", "Stinger", "Slide", "Zoom", "Fly", "Wipe"]; Accessible.name: "Automatic transition style" }
            ComboBox { id: transitionDirectionChoice; visible: transitionStyleChoice.currentIndex === 3 || transitionStyleChoice.currentIndex >= 5; Layout.fillWidth: true; model: ["Move left", "Move right", "Move up", "Move down"]; Accessible.name: "Transition direction" }
            Label { visible: transitionStyleChoice.currentIndex === 1; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: window.dim; text: "Merge: duplicate a scene, reposition its layers, then take between the two scenes. Shared layer identities animate position, size and opacity. Unmatched layers and different crops fade." }
            Label { text: "Duration in milliseconds" }
            SpinBox {
                id: fadeTime
                enabled: transitionStyleChoice.currentIndex !== 2
                from: 100
                to: 3000
                stepSize: 10
                editable: true
                Accessible.name: "Auto fade duration"
            }
            ColumnLayout {
                visible: transitionStyleChoice.currentIndex === 2
                Layout.fillWidth: true
                Label { Layout.fillWidth: true; elide: Text.ElideMiddle; text: studio.stinger.file || "No stinger selected" }
                RowLayout {
                    ActionButton { text: "Choose and prepare..."; enabled: studio.stinger.state !== "Preparing" && !studio.transitioning; onClicked: stingerPicker.open() }
                    ActionButton { text: "Clear"; enabled: !studio.transitioning; onClicked: studio.clearStinger() }
                }
                Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: studio.stinger.state + (studio.stinger.ready ? " · " + studio.stinger.durationMs + " ms · " + (studio.stinger.hasAudio ? "With audio" : "Silent") : "") + (studio.stinger.error ? " · " + studio.stinger.error : ""); color: studio.stinger.error ? window.red : window.dim }
                RowLayout {
                    Label { text: "Cut point (ms)" }
                    SpinBox { id: stingerCut; from: 0; to: 9999; editable: true; Accessible.name: "Stinger cut point in milliseconds" }
                    Label { text: "Audio" }
                    Slider { id: stingerGain; from: 0; to: 1; value: 1; Layout.fillWidth: true; Accessible.name: "Stinger audio volume" }
                    Label { text: Math.round(stingerGain.value * 100) + "%" }
                }
                ActionButton { text: "Apply cut point and volume"; enabled: studio.stinger.ready && !studio.transitioning; onClicked: studio.configureStinger(stingerCut.value, stingerGain.value) }
                Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: window.dim; text: "Choose a short video, with alpha if needed. Program switches at the cut point beneath the animation. Ready enables Stinger; Cut remains available. Up to 1080p, 10 seconds and 512 MiB decoded." }
            }
            CheckBox {
                id: fadeAudio
                enabled: !studio.blackedOut
                text: "Fade Program audio with fade to black"
            }
        }
    }
    FileDialog {
        id: stingerPicker
        title: "Prepare a stinger video"
        nameFilters: ["Video files (*.mov *.webm *.mkv *.mp4 *.avi)", "All files (*)"]
        onAccepted: studio.prepareStinger(selectedFile, stingerCut.value, stingerGain.value)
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
                     kind === "PDF" ? ["PDF documents (*.pdf)"] :
                     kind === "HTML" ? ["HTML documents (*.html *.htm)"] :
                     kind === "Audio" ? ["Audio (*.wav *.mp3 *.flac *.m4a *.aac *.ogg *.opus *.aiff *.wma)", "All files (*)"] :
                     window.videoFileFilters
        onAccepted: {
            window.showLibrary = true
            mediaSearch.clear()
            for (const file of selectedFiles) {
                const slot = kind === "Audio" ? studio.addAudioInput(file, false) : studio.addMediaInput(file, false)
                if (slot >= 0) {
                    window.chooseMedia(slot)
                    if (selectedFiles.length === 1 && window.loadedMediaCount < studio.loadedInputLimit &&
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
                text: "PDF document…"
                enabled: studio.pdfAvailable
                onClicked: changeSourceDialog.chooseFile("PDF")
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
                     kind === "PDF" ? ["PDF documents (*.pdf)"] :
                                        window.videoFileFilters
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
                    if (window.loadedMediaCount < studio.loadedInputLimit && studio.setMediaInputLoaded(added, true)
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
        property bool discoveringNdi: false
        property string ndiStatus: ""
        property var ndiChoices: []
        onOpened: networkAddress.forceActiveFocus()
        Timer {
            running: networkAddressDialog.visible && networkAddressDialog.discoveringNdi
            interval: 1000
            repeat: true
            triggeredOnStart: true
            onTriggered: {
                const sources = studio.ndiSources()
                if (JSON.stringify(sources) !== JSON.stringify(networkAddressDialog.ndiChoices))
                    networkAddressDialog.ndiChoices = sources
                networkAddressDialog.ndiStatus = sources.length ? "" : "Looking for NDI sources…"
            }
        }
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
                const added = networkAudioOnly.checked ? studio.addAudioInput(address, false) : studio.addNetworkInput(address, false)
                if (added < 0)
                    return
                window.showLibrary = true
                mediaSearch.clear()
                window.chooseMedia(added)
                if (window.loadedMediaCount < studio.loadedInputLimit)
                    studio.setMediaInputLoaded(added, true)
            }
        }
        contentItem: ColumnLayout {
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: window.dim
                text: studio.omtAvailable
                    ? "Use an RTSP, SRT, RTMP(S), HTTP(S), or OMT media address without a username or password."
                    : "Use an RTSP, SRT, RTMP(S), or HTTP(S) media address without a username or password."
            }
            EditorField {
                id: networkAddress
                Layout.fillWidth: true
                placeholderText: "rtsp://host/path, srt://host:port, or https://host/live.m3u8"
                Accessible.name: "Network stream address"
            }
            RowLayout {
                visible: studio.ndiAvailable
                Layout.fillWidth: true
                ActionButton {
                    text: "Find NDI sources"
                    enabled: !networkAddressDialog.discoveringNdi
                    onClicked: {
                        networkAddressDialog.discoveringNdi = studio.startNdiDiscovery()
                        if (!networkAddressDialog.discoveringNdi)
                            networkAddressDialog.ndiStatus = "NDI discovery is unavailable. Check the NDI runtime and plugin."
                    }
                }
                ComboBox {
                    Layout.fillWidth: true
                    visible: count > 0
                    model: networkAddressDialog.ndiChoices
                    textRole: "name"
                    valueRole: "url"
                    Accessible.name: "Discovered NDI source"
                    onActivated: networkAddress.text = currentValue
                }
            }
            Label {
                visible: networkAddressDialog.ndiStatus.length > 0
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: window.dim
                text: networkAddressDialog.ndiStatus
            }
            CheckBox {
                id: networkAudioOnly
                visible: !networkAddressDialog.inputId
                text: "Receive audio only (keep Program video)"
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

    Dialog {
        id: sceneLayouts
        objectName: "liveforgeSceneLayouts"
        anchors.centerIn: parent
        width: Math.min(610, window.width - 32)
        title: "Scene layouts"
        modal: true
        standardButtons: Dialog.Apply | Dialog.Cancel
        property int sceneSlot: -1
        property int preset: 0
        readonly property var layouts: [
            { name: "Inset right", boxes: [[0, 0, 1, 1], [.64, .63, .32, .32]] },
            { name: "Inset left", boxes: [[0, 0, 1, 1], [.04, .63, .32, .32]] },
            { name: "Side by side", boxes: [[.02, .26, .48, .48], [.50, .26, .48, .48]] },
            { name: "Feature + two", boxes: [[.01, .18, .64, .64], [.68, .16, .31, .31], [.68, .52, .31, .31]] }
        ]
        readonly property var sources: window.layerSources
        readonly property var savedLayout: scenePresetChoice.currentIndex > 0
            ? studio.savedSceneLayouts[scenePresetChoice.currentIndex - 1] : null
        readonly property int activeSourceCount: savedLayout ? savedLayout.sourceCount : (preset === 3 ? 3 : 2)
        readonly property var sourceSelectors: [firstLayoutSource, secondLayoutSource, thirdLayoutSource, fourthLayoutSource]

        function chooseSources() {
            const first = studio.scene.background === 1 && studio.scene.inset >= 0
                        ? studio.scene.inset : studio.scene.background
            firstLayoutSource.currentIndex = Math.max(0, sources.findIndex(input => input.slot === first))
            const second = studio.scene.inset !== first && studio.scene.inset >= 0 ? studio.scene.inset : 3
            secondLayoutSource.currentIndex = Math.max(0, sources.findIndex(input => input.slot === second))
            thirdLayoutSource.currentIndex = Math.max(0, sources.findIndex(input => input.slot === 4))
            fourthLayoutSource.currentIndex = 0
        }

        function applyLayout() {
            const chosen = sourceSelectors.slice(0, activeSourceCount).map(control => control.currentValue)
            const applied = savedLayout
                ? studio.applySavedSceneLayout(sceneSlot, scenePresetChoice.currentIndex - 1, chosen)
                : studio.applyScenePreset(sceneSlot, preset, chosen[0], chosen[1], chosen.length === 3 ? chosen[2] : -1)
            if (applied)
                close()
        }

        onApplied: applyLayout()
        Binding {
            target: sceneLayouts.standardButton(Dialog.Apply)
            property: "enabled"
            value: studio.sceneEditable && studio.preview === sceneLayouts.sceneSlot
                   && sceneLayouts.sourceSelectors.slice(0, sceneLayouts.activeSourceCount)
                       .every(control => control && control.currentIndex >= 0)
        }

        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: window.inputLabel(sceneLayouts.sceneSlot)
                textFormat: Text.PlainText
                font.weight: Font.DemiBold
                color: window.ink
                elide: Text.ElideRight
            }
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: scenePresetChoice
                    objectName: "liveforgeSavedLayouts"
                    Layout.fillWidth: true
                    model: [{ name: "Built-in layouts" }].concat(studio.savedSceneLayouts)
                    textRole: "name"
                    Accessible.name: "Saved scene layouts"
                }
                ActionButton {
                    compact: true
                    text: "Save current layout…"
                    enabled: studio.sceneEditable && studio.preview === sceneLayouts.sceneSlot
                    onClicked: {
                        saveSceneLayoutDialog.nameTaken = false
                        savedSceneName.text = ""
                        saveSceneLayoutDialog.open()
                    }
                }
            }
            RowLayout {
                visible: !sceneLayouts.savedLayout
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: sceneLayouts.layouts
                    delegate: Button {
                        id: layoutCard
                        required property int index
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: 0
                        onClicked: sceneLayouts.preset = index
                        Accessible.name: modelData.name
                        padding: 8
                        background: Rectangle {
                            radius: 6
                            color: layoutCard.hovered ? "#303a35" : window.surface
                            border.color: sceneLayouts.preset === layoutCard.index || layoutCard.activeFocus ? window.green : window.edge
                        }
                        contentItem: ColumnLayout {
                            spacing: 6
                            Rectangle {
                                id: layoutCanvas
                                Layout.fillWidth: true
                                Layout.preferredHeight: 62
                                color: "#101612"
                                Repeater {
                                    model: layoutCard.modelData.boxes
                                    delegate: Rectangle {
                                        required property int index
                                        required property var modelData
                                        x: layoutCanvas.width * modelData[0]
                                        y: layoutCanvas.height * modelData[1]
                                        width: layoutCanvas.width * modelData[2]
                                        height: layoutCanvas.height * modelData[3]
                                        color: ["#3b6757", "#456282", "#715b47"][index]
                                        border.color: "#9ebdb0"
                                        Label {
                                            anchors.centerIn: parent
                                            text: ["A", "B", "C"][index]
                                            color: window.ink
                                            font.pixelSize: 11
                                        }
                                    }
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: layoutCard.modelData.name
                                color: window.ink
                                font.pixelSize: 12
                                horizontalAlignment: Text.AlignHCenter
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                Label { text: "A"; color: window.ink }
                ComboBox {
                    id: firstLayoutSource
                    Layout.fillWidth: true
                    model: sceneLayouts.sources
                    textRole: "name"; valueRole: "slot"
                    Accessible.name: "Source A"
                }
                Label { visible: sceneLayouts.activeSourceCount >= 2; text: "B"; color: window.ink }
                ComboBox {
                    id: secondLayoutSource
                    visible: sceneLayouts.activeSourceCount >= 2
                    objectName: "liveforgeLayoutSourceB"
                    Layout.fillWidth: true
                    model: sceneLayouts.sources
                    textRole: "name"; valueRole: "slot"
                    Accessible.name: "Source B"
                }
                Label { visible: sceneLayouts.activeSourceCount >= 3; text: "C"; color: window.ink }
                ComboBox {
                    id: thirdLayoutSource
                    visible: sceneLayouts.activeSourceCount >= 3
                    Layout.fillWidth: true
                    model: sceneLayouts.sources
                    textRole: "name"; valueRole: "slot"
                    Accessible.name: "Source C"
                }
                Label { visible: sceneLayouts.activeSourceCount >= 4; text: "D"; color: window.ink }
                ComboBox {
                    id: fourthLayoutSource
                    visible: sceneLayouts.activeSourceCount >= 4
                    Layout.fillWidth: true
                    model: sceneLayouts.sources
                    textRole: "name"; valueRole: "slot"
                    Accessible.name: "Source D"
                }
            }
            Label {
                Layout.fillWidth: true
                text: "Replaces the scene’s layers in Preview. Use Undo in the scene editor to restore them."
                color: window.dim
                wrapMode: Text.WordWrap
            }
        }
    }

    Dialog {
        id: saveSceneLayoutDialog
        anchors.centerIn: parent
        width: 380
        title: "Save scene layout"
        modal: true
        standardButtons: Dialog.Apply | Dialog.Cancel
        property bool nameTaken: false
        onOpened: savedSceneName.forceActiveFocus()
        onApplied: {
            if (studio.saveSceneLayout(sceneLayouts.sceneSlot, savedSceneName.text)) {
                scenePresetChoice.currentIndex = studio.savedSceneLayouts.length
                close()
            } else {
                nameTaken = true
            }
        }
        Binding {
            target: saveSceneLayoutDialog.standardButton(Dialog.Apply)
            property: "enabled"
            value: savedSceneName.text.trim().length > 0
        }
        contentItem: ColumnLayout {
            EditorField {
                id: savedSceneName
                Layout.fillWidth: true
                placeholderText: "Layout name"
                Accessible.name: "Layout name"
                maximumLength: 80
                onTextEdited: saveSceneLayoutDialog.nameTaken = false
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: saveSceneLayoutDialog.nameTaken ? "Could not save. Use a unique name and a scene with an assigned source."
                      : "Saves framing and layer adjustments for reuse with other sources."
                color: saveSceneLayoutDialog.nameTaken ? window.red : window.dim
            }
        }
    }

    FileDialog {
        id: lutFileDialog
        title: "Load a 3D LUT"
        nameFilters: ["3D LUT (*.cube)"]
        property int targetScene: -1
        property int targetLayer: 0
        onAccepted: {
            if (studio.sceneEditorSlot === targetScene)
                studio.configureLayerLut(targetLayer, selectedFile, false)
        }
    }
    SceneInspector {
        id: sceneInspector
        objectName: "liveforgeSceneInspector"
        parent: monitorRow
        title: window.inputLabel(studio.sceneEditorSlot)
        property int selectedLayer: 1
        property bool showSafeAreas: true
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
        readonly property int matteLayer: visible && chromaMode && matteSwitch.checked && matteSwitch.enabled
                                          ? selectedLayer : -1
        onMatteLayerChanged: studio.setLayerMattePreview(matteLayer)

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
        SafeAreaSwitch {
            checked: sceneInspector.showSafeAreas
            onToggled: sceneInspector.showSafeAreas = checked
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
                visible: sceneInspector.colorMode && sceneInspector.settings.source >= 0
                enabled: studio.sceneEditable
                Label { Layout.fillWidth: true; elide: Text.ElideMiddle; text: sceneInspector.colorSettings.lutPath || "No 3D LUT"; color: window.dim }
                RowLayout {
                    ActionButton { compact: true; text: "Load LUT…"; onClicked: { lutFileDialog.targetScene = studio.sceneEditorSlot; lutFileDialog.targetLayer = sceneInspector.selectedLayer; lutFileDialog.open() } }
                    CheckBox { text: "Bypass LUT"; enabled: !!sceneInspector.colorSettings.lutPath; checked: sceneInspector.colorSettings.lutBypass === true; onToggled: studio.bypassLayerLut(sceneInspector.selectedLayer, checked) }
                    ActionButton { compact: true; text: "Clear"; onClicked: studio.configureLayerLut(sceneInspector.selectedLayer, "", false) }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: sceneInspector.chromaMode && sceneInspector.settings.source >= 0
                ComboBox {
                    Layout.fillWidth: true
                    Accessible.name: "Key mode"
                    model: ["Off", "Green", "Blue", "Luma"]
                    currentIndex: sceneInspector.chromaSettings.mode
                    enabled: studio.chromaAvailable && sceneInspector.chromaSourceSupported
                    onActivated: sceneInspector.updateChroma(currentIndex, sceneInspector.chromaSettings.angle)
                }
                CheckBox {
                    id: matteSwitch
                    objectName: "liveforgeLayerMatteSwitch"
                    text: "Show matte"
                    enabled: studio.chromaAvailable && studio.sceneEditable && studio.preview === studio.sceneEditorSlot
                             && sceneInspector.chromaSourceSupported && sceneInspector.chromaSettings.mode !== 0
                             && sceneInspector.settings.visible && sceneInspector.settings.source >= 0
                    Accessible.description: "White is opaque, black is transparent, and gray is partially transparent."
                }
                VideoMonitor {
                    id: matteDisplay
                    objectName: "liveforgeLayerMatteMonitor"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(112, width * 9 / 16)
                    visible: sceneInspector.matteLayer >= 0
                    matte: true
                    Accessible.name: "Selected layer matte"
                    Label {
                        anchors.centerIn: parent
                        visible: !matteDisplay.hasPicture
                        text: "Waiting for keyed video"
                        color: window.dim
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: studio.chromaAvailable && sceneInspector.chromaSourceSupported
                    Label { text: sceneInspector.chromaSettings.mode === 3 ? "Luma threshold" : "Tolerance"; color: window.dim }
                    Item { Layout.fillWidth: true }
                    Label {
                        text: sceneInspector.chromaSettings.mode === 3
                              ? Math.round(sceneInspector.chromaSettings.angle * 100 / 90) + "%"
                              : sceneInspector.chromaSettings.angle + "°"
                        color: window.dim
                    }
                }
                Slider {
                    Layout.fillWidth: true
                    Accessible.name: sceneInspector.chromaSettings.mode === 3 ? "Luma threshold" : "Chroma key tolerance"
                    visible: studio.chromaAvailable && sceneInspector.chromaSourceSupported
                    enabled: sceneInspector.chromaSettings.mode !== 0
                    from: 0
                    to: 90
                    stepSize: 1
                    value: sceneInspector.chromaSettings.angle
                    onPressedChanged: pressed ? studio.beginSceneEdit() : studio.endSceneEdit()
                    onMoved: sceneInspector.updateChroma(sceneInspector.chromaSettings.mode, Math.round(value))
                }
                Repeater {
                    model: [
                        { key: "noiseRadius", name: "Noise radius", maximum: 64 },
                        { key: "darkSensitivity", name: "Dark sensitivity", maximum: 128 },
                        { key: "lightSensitivity", name: "Light sensitivity", maximum: 128 },
                        { key: "despill", name: "Despill", maximum: 100 }
                    ]
                    delegate: ColumnLayout {
                        id: chromaAdjustment
                        required property var modelData
                        Layout.fillWidth: true
                        visible: studio.chromaAvailable && sceneInspector.chromaSourceSupported
                                 && sceneInspector.chromaSettings.mode !== 0
                                 && (sceneInspector.chromaSettings.mode !== 3 || modelData.key === "noiseRadius")
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                text: sceneInspector.chromaSettings.mode === 3 ? "Softness" : chromaAdjustment.modelData.name
                                color: window.dim
                            }
                            Item { Layout.fillWidth: true }
                            Label {
                                text: String(chromaSlider.value) + (chromaAdjustment.modelData.key === "despill" ? "%" : "")
                                color: window.dim
                            }
                        }
                        Slider {
                            id: chromaSlider
                            Layout.fillWidth: true
                            from: 0
                            to: chromaAdjustment.modelData.maximum
                            stepSize: 1
                            value: sceneInspector.chromaSettings[chromaAdjustment.modelData.key] || 0
                            Accessible.name: chromaAdjustment.modelData.name
                            onPressedChanged: pressed ? studio.beginSceneEdit() : studio.endSceneEdit()
                            onMoved: {
                                if (chromaAdjustment.modelData.key === "despill") {
                                    studio.setLayerDespill(sceneInspector.selectedLayer, Math.round(value))
                                    return
                                }
                                const key = Object.assign({}, sceneInspector.chromaSettings,
                                                          {[chromaAdjustment.modelData.key]: Math.round(value)})
                                studio.tuneLayerChroma(sceneInspector.selectedLayer, key.noiseRadius,
                                                      key.darkSensitivity, key.lightSensitivity)
                            }
                        }
                    }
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
        nameFilters: window.videoFileFilters
        onAccepted: studio.appendPlaylist(selectedFiles)
    }
    Dialog {
        id: inputNameDialog
        objectName: "liveforgeRenameInput"
        property int slot: -1
        property string inputId: ""
        anchors.centerIn: parent
        width: 360
        title: "Rename input"
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            inputName.forceActiveFocus()
            inputName.selectAll()
        }
        onAccepted: {
            if (!inputId) {
                studio.renameBuiltInInput(slot, inputName.text)
                return
            }
            const entry = studio.mediaInputs.find(input => input.id === inputId)
            if (entry)
                studio.renameMediaInput(entry.slot, inputName.text)
        }
        contentItem: EditorField {
            id: inputName
            objectName: "liveforgeInputNameField"
            maximumLength: 80
            Accessible.name: "Input name"
            onAccepted: if (text.trim().length > 0) inputNameDialog.accept()
        }
        Binding {
            target: inputNameDialog.standardButton(Dialog.Ok)
            property: "enabled"
            value: inputName.text.trim().length > 0
        }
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
    ToolPanel {
        id: playlistDialog
        objectName: "liveforgePlaylist"
        width: Math.min(740, window.width - 32)
        title: "Playlist and rundown"
        readonly property var selectedCue: studio.playlistNames.length > 0
                                           ? studio.playlistCue(playlistList.currentIndex) : ({})
        function canEdit(row: int): bool {
            return row >= 0 && row < playlistList.count
                && (!studio.playlistRunning || row > studio.playlistIndex)
        }
        function fallbackChoices(): var {
            const sources = studio.mediaInputs.filter(input => input.playlistFallback)
            const choices = [{name: "None", id: ""}]
            for (const input of sources) {
                const state = input.playlistFallbackReady ? "" : " · Unavailable"
                choices.push({name: input.name + state, id: input.id})
            }
            if (studio.playlistFallbackId && !sources.some(input => input.id === studio.playlistFallbackId))
                choices.push({name: "Missing fallback", id: studio.playlistFallbackId})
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
        panelContent: ColumnLayout {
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
                        const state = studio.playlistCueStates[index]
                        if (state)
                            return name + " · " + state
                        if (studio.nextPlaylistIndex === index)
                            return name + " · Up next"
                                + (studio.nextPlaylistStatus ? " · " + studio.nextPlaylistStatus : "")
                        return name
                    }
                    highlighted: ListView.isCurrentItem
                    onClicked: playlistList.currentIndex = index
                    onDoubleClicked: {
                        if (playlistDialog.canEdit(index) && studio.playlistCue(index).type)
                            playlistCueEditor.openCue(index)
                    }
                }
                Label {
                    text: "Add clips or rundown cues."
                    visible: playlistList.count === 0
                }
            }
            RowLayout {
                ActionButton { text: "Add clips…"; onClicked: playlistFiles.open() }
                ActionButton {
                    objectName: "liveforgeAddRundownCue"
                    text: "Add cue…"
                    onClicked: playlistCueEditor.openCue(-1)
                }
                ActionButton {
                    text: playlistDialog.selectedCue.type ? "Edit cue…" : "Trim…"
                    enabled: playlistDialog.canEdit(playlistList.currentIndex)
                    onClicked: {
                        if (playlistDialog.selectedCue.type) {
                            playlistCueEditor.openCue(playlistList.currentIndex)
                        } else {
                            playlistTrim.index = playlistList.currentIndex
                            playlistTrim.open()
                        }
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
                    text: "Next cue"
                    visible: studio.playlistRunning
                    enabled: studio.nextPlaylistIndex >= 0 && studio.nextPlaylistIndex !== studio.playlistIndex && !studio.transitioning
                    onClicked: studio.nextPlaylistClip()
                }
                ActionButton {
                    text: "Dry run…"
                    visible: !studio.playlistRunning
                    enabled: playlistList.count > 0 && !studio.playlistRunning
                    onClicked: rehearsalDialog.openPlaylist(Math.max(0, playlistList.currentIndex))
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
                Label { text: "Fallback source" }
                ComboBox {
                    Layout.preferredWidth: 245
                    model: playlistDialog.fallbackChoices()
                    textRole: "name"
                    valueRole: "id"
                    currentIndex: model.findIndex(choice => choice.id === studio.playlistFallbackId)
                    Accessible.name: "Fallback source when the playlist runs out of playable clips"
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
        id: playlistCueEditor
        objectName: "liveforgeRundownCueEditor"
        parent: playlistDialog.contentItem
        anchors.centerIn: parent
        width: Math.min(460, playlistDialog.width - 32)
        title: cueIndex < 0 ? "Add rundown cue" : "Edit rundown cue"
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        property int cueIndex: -1
        readonly property bool takeCue: cueKind.currentIndex === 0
        readonly property bool overlayCue: cueKind.currentIndex === 1
        readonly property bool audioCue: cueKind.currentIndex === 2
        readonly property bool waitCue: cueKind.currentIndex === 3
        readonly property bool valid: (!takeCue && !audioCue || cueTarget.currentIndex >= 0)
                                      && (cueIndex < 0 || playlistDialog.canEdit(cueIndex))
        function openCue(index: int) {
            cueIndex = index
            const cue = studio.playlistCue(index)
            const kind = ["take", "overlay", "audio", "wait"].indexOf(cue.type)
            cueKind.currentIndex = kind < 0 ? 0 : kind
            cueTarget.model = studio.rundownCueTargets(audioCue)
            cueTarget.currentIndex = cue.target ? cueTarget.indexOfValue(cue.target) : 0
            cueFade.currentIndex = takeCue && cue.durationMs > 0 ? cueFade.indexOfValue(cue.style || "fade") : 0
            cueFadeMs.value = takeCue && cue.durationMs > 0 ? cue.durationMs : 500
            cueWaitMs.value = waitCue ? cue.durationMs : 1000
            cueChannel.value = overlayCue ? cue.channel + 1 : 1
            cueLive.checked = overlayCue ? cue.live : true
            cueGain.value = audioCue ? Math.round(cue.gain * 100) : 100
            cueMute.checked = audioCue && cue.muted
            open()
        }
        onAccepted: {
            if (!valid)
                return
            const key = ["take", "overlay", "audio", "wait"][cueKind.currentIndex]
            let cue = { type: key }
            if (takeCue) {
                cue.target = cueTarget.currentValue
                cue.durationMs = cueFade.currentValue === "cut" ? 0 : cueFadeMs.value
                cue.style = cueFade.currentValue
            } else if (overlayCue) {
                cue.channel = cueChannel.value - 1
                cue.live = cueLive.checked
            } else if (audioCue) {
                cue.target = cueTarget.currentValue
                cue.gain = cueGain.value / 100
                cue.muted = cueMute.checked
            } else {
                cue.durationMs = cueWaitMs.value
            }
            studio.setPlaylistCue(cueIndex, cue)
        }
        Binding {
            target: playlistCueEditor.standardButton(Dialog.Ok)
            property: "enabled"
            value: playlistCueEditor.valid
        }
        contentItem: GridLayout {
            columns: 2
            Label { text: "Type" }
            ComboBox {
                id: cueKind
                objectName: "liveforgeRundownCueType"
                Layout.fillWidth: true
                Accessible.name: "Rundown cue type"
                model: ["Transition", "Overlay", "Audio", "Wait"]
                onActivated: {
                    cueTarget.model = studio.rundownCueTargets(playlistCueEditor.audioCue)
                    cueTarget.currentIndex = 0
                }
            }
            Label { text: "Source"; visible: cueTarget.visible }
            ComboBox {
                id: cueTarget
                Layout.fillWidth: true
                visible: playlistCueEditor.takeCue || playlistCueEditor.audioCue
                Accessible.name: "Rundown source"
                model: studio.rundownCueTargets(playlistCueEditor.audioCue)
                textRole: "name"
                valueRole: "id"
            }
            Label { text: "Transition"; visible: cueFade.visible }
            ComboBox {
                id: cueFade
                Layout.fillWidth: true
                visible: playlistCueEditor.takeCue
                Accessible.name: "Transition type"
                textRole: "label"
                valueRole: "style"
                model: [{label: "Cut", style: "cut"}, {label: "Fade", style: "fade"},
                        {label: "Merge", style: "merge"}, {label: "Stinger", style: "stinger"},
                        {label: "Slide", style: "slide"}, {label: "Wipe", style: "wipe"},
                        {label: "Zoom", style: "zoom"}, {label: "Fly", style: "fly"}]
            }
            Label { text: "Transition duration (ms)"; visible: cueFadeMs.visible }
            SpinBox {
                id: cueFadeMs
                visible: playlistCueEditor.takeCue && cueFade.currentIndex > 0 && cueFade.currentValue !== "stinger"
                from: 100; to: 3000; stepSize: 100; editable: true
                Accessible.name: "Transition duration in milliseconds"
            }
            Label { text: "Overlay channel"; visible: cueChannel.visible }
            SpinBox {
                id: cueChannel
                visible: playlistCueEditor.overlayCue
                from: 1; to: 8; editable: true
                Accessible.name: "Overlay channel"
            }
            CheckBox {
                id: cueLive
                Layout.columnSpan: 2
                visible: playlistCueEditor.overlayCue
                text: "Take the prepared overlay on this channel"
            }
            Label { text: "Gain (%)"; visible: cueGain.visible }
            SpinBox {
                id: cueGain
                visible: playlistCueEditor.audioCue
                from: 0; to: 100; editable: true
                Accessible.name: "Audio gain percent"
            }
            CheckBox {
                id: cueMute
                Layout.columnSpan: 2
                visible: playlistCueEditor.audioCue
                text: "Mute source"
            }
            Label { text: "Wait duration (ms)"; visible: cueWaitMs.visible }
            SpinBox {
                id: cueWaitMs
                objectName: "liveforgeRundownWaitMs"
                visible: playlistCueEditor.waitCue
                from: 100; to: 3600000; stepSize: 100; editable: true
                Accessible.name: "Wait duration in milliseconds"
            }
        }
    }
    ToolPanel {
        id: rundownDialog
        objectName: "liveforgeRundownSchedule"
        width: Math.min(740, window.width - 64)
        title: "Rundown schedule"
        readonly property var selected: studio.rundownStarts[rundownList.currentIndex] ?? null
        panelContent: ColumnLayout {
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
            CheckBox {
                text: "Hold starts when this project opens"
                checked: studio.rundownHoldOnOpen
                onToggled: studio.rundownHoldOnOpen = checked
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
                    onDoubleClicked: {
                        if (modelData.editable && playlistList.count > 0)
                            scheduledStart.openStart(modelData)
                    }
                    text: modelData.local + " · " + modelData.zone + " · " + modelData.mode
                        + "\n" + (modelData.clip || "Missing cue") + " · " + modelData.state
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
                                visible: rundownList.count === 0
                    text: "No scheduled starts."
                }
            }
            RowLayout {
                ActionButton {
                    text: "Add start…"
                    enabled: playlistList.count > 0
                    onClicked: scheduledStart.openStart(null)
                }
                ActionButton {
                    text: "Edit start…"
                    enabled: rundownDialog.selected?.editable === true && playlistList.count > 0
                    onClicked: scheduledStart.openStart(rundownDialog.selected)
                }
                ActionButton {
                    text: "Remove start"
                    enabled: rundownDialog.selected !== null
                    onClicked: studio.removeRundownStart(rundownDialog.selected.id)
                }
                Item { Layout.fillWidth: true }
                ActionButton {
                    objectName: "liveforgeScheduleDryRun"
                    text: "Dry run…"
                    enabled: rundownList.count > 0
                    onClicked: rehearsalDialog.openSchedule(rundownDialog.selected?.id ?? "")
                }
            }
        }
    }
    Dialog {
        id: scheduledStart
        objectName: "liveforgeScheduledStart"
        anchors.centerIn: parent
        width: 520
        title: original ? "Edit playlist start" : "Schedule a playlist start"
        modal: true
        property string error: ""
        property var original: null
        function openStart(entry) {
            original = entry
            open()
        }
        onOpened: {
            scheduledClip.currentIndex = original ? original.clipIndex : Math.max(0, playlistList.currentIndex)
            scheduledTime.text = original ? original.local : Qt.formatDateTime(new Date(Date.now() + 60000), "yyyy-MM-dd HH:mm:ss")
            scheduledZone.text = original ? original.zone : studio.rundownDefaultZone()
            scheduledOccurrence.currentIndex = original ? original.occurrence : 0
            scheduledMode.currentIndex = original?.hard ? 1 : 0
            scheduledGrace.value = original?.grace ?? 30
            error = ""
            if (original && scheduledClip.currentIndex >= 0) {
                scheduledTime.forceActiveFocus()
                scheduledTime.selectAll()
            } else {
                scheduledClip.forceActiveFocus()
            }
        }
        contentItem: GridLayout {
            columns: 2
            columnSpacing: 12
            rowSpacing: 8
            Label { text: "First cue" }
            ComboBox {
                id: scheduledClip
                Layout.fillWidth: true
                model: studio.playlistNames
                Accessible.name: "First cue"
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
                text: scheduledStart.original ? "Save start" : "Add start"
                accent: true
                onClicked: {
                    scheduledStart.error = studio.addRundownStart(scheduledClip.currentIndex,
                        scheduledTime.text, scheduledZone.text, scheduledOccurrence.currentIndex,
                        scheduledMode.currentIndex === 1, scheduledGrace.value, scheduledStart.original?.id ?? "")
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
    ToolPanel {
        id: rehearsalDialog
        objectName: "liveforgeRundownRehearsal"
        transientParent: scheduled ? rundownDialog : playlistDialog
        width: Math.min(scheduled ? 660 : 560, window.width - 48)
        title: scheduled ? "Schedule dry run" : "Playlist dry run"
        property bool scheduled: false
        property var starts: []
        property var actions: []
        readonly property var selectedStart: starts[rehearsalStarts.currentIndex] ?? null
        function updateScheduleActions() {
            actions = selectedStart?.rehearsable ? studio.rehearsePlaylist(selectedStart.clipIndex) : []
        }
        function openPlaylist(index: int) {
            scheduled = false
            actions = studio.rehearsePlaylist(index)
            open()
        }
        function openSchedule(id: string) {
            scheduled = true
            starts = studio.rehearseRundown()
            rehearsalStarts.currentIndex = Math.max(0, starts.findIndex(entry => entry.id === id))
            updateScheduleActions()
            open()
            rehearsalStarts.positionViewAtIndex(rehearsalStarts.currentIndex, ListView.Contain)
            rehearsalStarts.forceActiveFocus()
        }
        panelContent: ColumnLayout {
            ListView {
                id: rehearsalStarts
                objectName: "liveforgeRehearsalStarts"
                visible: rehearsalDialog.scheduled
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(144, rehearsalDialog.starts.length * 44)
                clip: true
                model: rehearsalDialog.starts
                onCurrentIndexChanged: if (rehearsalDialog.scheduled) rehearsalDialog.updateScheduleActions()
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: cueRow
                    required property int index
                    required property var modelData
                    width: ListView.view.width
                    height: 44
                    topPadding: 4
                    bottomPadding: 4
                    highlighted: ListView.isCurrentItem
                    readonly property string startLabel: modelData.local + " · " + modelData.zone + " · " + modelData.mode
                    readonly property string statusLabel: modelData.state + (modelData.conflict ? " · Time conflict" : "")
                    readonly property string clipLabel: modelData.clip || "Missing cue"
                    text: startLabel + ". " + statusLabel + ". " + clipLabel
                    contentItem: Column {
                        spacing: 2
                        Label {
                            width: parent.width
                            text: cueRow.startLabel
                            elide: Text.ElideRight
                            color: cueRow.highlighted ? window.surface : window.ink
                        }
                        Label {
                            width: parent.width
                            text: cueRow.statusLabel + " · " + cueRow.clipLabel
                            elide: Text.ElideRight
                            color: cueRow.highlighted ? window.surface : window.dim
                        }
                    }
                    onClicked: rehearsalStarts.currentIndex = index
                }
            }
            Label {
                Layout.fillWidth: true
                visible: rehearsalDialog.scheduled && rehearsalDialog.selectedStart !== null
                text: rehearsalDialog.selectedStart
                    ? "UTC " + rehearsalDialog.selectedStart.utc + " · Late window " + rehearsalDialog.selectedStart.grace + " s"
                    : ""
                color: window.dim
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: rehearsalDialog.scheduled && studio.rundownArmed && studio.rundownSaved && !studio.rundownHeld
                text: "The armed schedule continues during rehearsal."
                color: window.dim
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: rehearsalDialog.actions.length > 0
                wrapMode: Text.WordWrap
                text: "File access is checked here. Codecs are checked during playback."
                color: window.dim
            }
            ListView {
                objectName: "liveforgeRehearsalActions"
                visible: rehearsalDialog.actions.length > 0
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
                    text: modelData.action + (modelData.name ? " · " + modelData.name + range : "")
                          + (duration ? " · " + duration : "")
                          + (modelData.skipped && !modelData.path ? " · Unavailable" : "")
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
        onAccepted: studio.recordTo(selectedFile, programRecordProfile.currentIndex, programRecordBuses.selectedBuses)
    }
    component RecordingBusTracks: ColumnLayout {
        id: busOptions
        property int excludedBus: -1
        property int choices: 0
        readonly property int selectedBuses: excludedBus < 0 ? choices : choices & ~(1 << excludedBus)
        Label { text: "Additional audio tracks" }
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            Repeater {
                model: studio.audioBusNames
                delegate: CheckBox {
                    required property int index
                    required property string modelData
                    Layout.fillWidth: true
                    enabled: index !== busOptions.excludedBus
                    checked: index !== busOptions.excludedBus && (busOptions.choices & (1 << index)) !== 0
                    text: modelData
                    onToggled: {
                        if (checked)
                            busOptions.choices |= 1 << index
                        else
                            busOptions.choices &= ~(1 << index)
                    }
                }
            }
        }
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
        contentItem: ColumnLayout {
            ComboBox {
                id: programRecordProfile
                Layout.fillWidth: true
                model: studio.recordingProfiles
                Accessible.name: "Recorder A video profile"
            }
            RecordingBusTracks {
                id: programRecordBuses
                Layout.fillWidth: true
                excludedBus: 0
            }
        }
    }
    Dialog {
        id: recordingSegmentDialog
        anchors.centerIn: parent
        width: Math.min(420, window.width - 40)
        title: "Recording segment limits"
        modal: true
        footer: DialogButtonBox {
            ActionButton {
                text: "Cancel"
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            ActionButton {
                text: "Apply to new recordings"
                enabled: segmentTime.value > 0 || segmentSize.value > 0
                accent: true
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onOpened: {
            const limits = studio.recordingSegmentLimits()
            segmentTime.value = limits.seconds
            segmentSize.value = limits.mebibytes
        }
        onAccepted: studio.configureRecordingSegments(segmentTime.value, segmentSize.value)
        contentItem: GridLayout {
            columns: 2
            Label { text: "Duration (seconds)" }
            SpinBox {
                id: segmentTime
                to: 2147483647
                editable: true
                Accessible.name: "Segment duration in seconds"
            }
            Label { text: "Size (MiB)" }
            SpinBox {
                id: segmentSize
                to: 2147483647
                editable: true
                Accessible.name: "Segment size in mebibytes"
            }
            Label {
                Layout.columnSpan: 2
                Layout.fillWidth: true
                text: "Enter 0 to turn off a limit. Segments split on video keyframes."
                wrapMode: Text.WordWrap
            }
        }
    }
    Dialog {
        id: remoteDialog
        anchors.centerIn: parent
        width: Math.min(540, window.width - 40)
        title: "Remote control"
        standardButtons: Dialog.Close
        property url certificate
        property url privateKey
        property string error: ""
        onOpened: error = ""

        contentItem: ColumnLayout {
            spacing: 9
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: remoteScope
                    Layout.fillWidth: true
                    enabled: !remoteControl.running
                    model: ["This computer", "Local network (HTTPS)"]
                    Accessible.name: "Remote access scope"
                }
                SpinBox {
                    id: remotePort
                    enabled: !remoteControl.running
                    from: 1024
                    to: 65535
                    value: 8765
                    editable: true
                    Accessible.name: "Remote control port"
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: remoteScope.currentIndex === 1 && !remoteControl.running
                ActionButton {
                    compact: true
                    text: remoteDialog.certificate.toString() ? "Replace certificate…" : "Choose certificate…"
                    onClicked: remoteCertificateDialog.open()
                }
                ActionButton {
                    compact: true
                    text: remoteDialog.privateKey.toString() ? "Replace private key…" : "Choose private key…"
                    onClicked: remotePrivateKeyDialog.open()
                }
            }
            Label {
                Layout.fillWidth: true
                visible: remoteScope.currentIndex === 1 && !remoteControl.running
                text: "Use a trusted PEM certificate and an unencrypted RSA or EC key."
                color: window.dim
                wrapMode: Text.WordWrap
            }
            ActionButton {
                compact: true
                accent: !remoteControl.running
                live: remoteControl.running
                text: remoteControl.running ? "Stop remote control" : "Start remote control"
                onClicked: {
                    remoteDialog.error = ""
                    if (remoteControl.running)
                        remoteControl.stop()
                    else
                        remoteDialog.error = remoteControl.start(remotePort.value, remoteScope.currentIndex === 1,
                                                                 remoteDialog.certificate, remoteDialog.privateKey)
                }
            }
            Repeater {
                model: remoteControl.addresses
                delegate: EditorField {
                    required property string modelData
                    Layout.fillWidth: true
                    readOnly: true
                    text: modelData
                    Accessible.name: "Remote panel address"
                }
            }
            Label { visible: remoteControl.running; text: "Access code"; color: window.dim }
            EditorField {
                Layout.fillWidth: true
                visible: remoteControl.running
                readOnly: true
                text: remoteControl.token
                Accessible.name: "Remote panel access code"
            }
            Label {
                Layout.fillWidth: true
                visible: remoteDialog.error.length > 0
                text: remoteDialog.error
                color: window.red
                wrapMode: Text.WordWrap
            }
        }
    }
    FileDialog {
        id: overlayDataPicker
        title: "Link a title data file"
        nameFilters: ["Title data (*.json *.csv)"]
        onAccepted: {
            overlayDataDialog.dataFile = selectedFile
            overlayDataDialog.invalid = false
        }
    }
    FileDialog {
        id: remoteCertificateDialog
        title: "Choose the TLS certificate"
        nameFilters: ["PEM certificate (*.pem *.crt)", "All files (*)"]
        onAccepted: remoteDialog.certificate = selectedFile
    }
    FileDialog {
        id: remotePrivateKeyDialog
        title: "Choose the TLS private key"
        nameFilters: ["PEM private key (*.pem *.key)", "All files (*)"]
        onAccepted: remoteDialog.privateKey = selectedFile
    }

    ToolPanel {
        id: lumaScope
        objectName: "liveforgeLumaScope"
        property alias scopeIndex: scopeMode.currentIndex
        property alias sourceIndex: scopeSource.currentIndex
        width: Math.min(535, window.width - 40)
        title: "Video scopes"
        panelContent: ColumnLayout {
            spacing: 8
            RowLayout {
                ComboBox {
                    id: scopeSource
                    model: ["Preview", "Program"]
                    Accessible.name: "Scope source"
                }
                ComboBox {
                    id: scopeMode
                    Layout.preferredWidth: 175
                    model: ["Luma histogram", "Luma waveform", "Vectorscope"]
                    Accessible.name: "Scope"
                }
            }
            Loader {
                Layout.fillWidth: true
                Layout.preferredHeight: scopeMode.currentIndex === 2 ? 240 : 185
                active: lumaScope.visible
                sourceComponent: VideoMonitor {
                    scope: [VideoMonitor.Histogram, VideoMonitor.Waveform, VideoMonitor.Vectorscope][scopeMode.currentIndex]
                    program: scopeSource.currentIndex === 1
                    Accessible.name: scopeMode.currentText
                }
            }
            RowLayout {
                visible: scopeMode.currentIndex === 0
                Layout.fillWidth: true
                Label { text: "0"; color: window.dim }
                Item { Layout.fillWidth: true }
                Label { text: "64"; color: window.dim }
                Item { Layout.fillWidth: true }
                Label { text: "128"; color: window.dim }
                Item { Layout.fillWidth: true }
                Label { text: "192"; color: window.dim }
                Item { Layout.fillWidth: true }
                Label { text: "255"; color: window.dim }
            }
        }
    }

    FileDialog {
        id: inputSequenceFiles
        property int appendSlot: -1
        property string kind: "images"
        title: "Add " + (kind === "images" ? "image list" : kind + " playlist")
        fileMode: FileDialog.OpenFiles
        nameFilters: kind === "images" ? ["Images (*.png *.jpg *.jpeg *.webp *.bmp)"] :
                     kind === "audio" ? ["Audio (*.wav *.mp3 *.flac *.m4a *.aac *.ogg *.opus *.aiff *.wma)", "All files (*)"] :
                     window.videoFileFilters
        onAccepted: {
            if (appendSlot >= 0) {
                studio.appendSequenceFiles(appendSlot, selectedFiles)
                return
            }
            const slot = studio.addSequenceInput(kind, selectedFiles)
            if (slot >= 0) {
                window.chooseMedia(slot)
                studio.select(slot)
                inputListPanel.slot = slot
                inputListPanel.open()
            }
        }
    }

    ToolPanel {
        id: inputListPanel
        objectName: "liveforgeInputList"
        title: input ? input.name : "Input playlist"
        width: 860; height: 700
        property int slot: -1
        readonly property var input: studio.mediaInputs.find(entry => entry.slot === slot)
        readonly property var transport: studio.inputTransports[String(slot)] || { available: false, items: [], count: 0, index: 0, loop: false, playing: false }
        panelContent: ColumnLayout {
            spacing: 10
            Label { text: inputListPanel.input ? inputListPanel.input.state + " · " + (inputListPanel.transport.index + 1) + " / " + inputListPanel.transport.count : "Input removed" }
            RowLayout {
                enabled: inputListPanel.transport.available
                ActionButton { text: "Previous"; enabled: inputListPanel.transport.index > 0 || inputListPanel.transport.loop; onClicked: studio.stepInput(inputListPanel.slot, -1) }
                ActionButton { text: "Play"; accent: inputListPanel.transport.playing; onClicked: studio.playInput(inputListPanel.slot, true) }
                ActionButton { text: "Pause"; onClicked: studio.playInput(inputListPanel.slot, false) }
                ActionButton { text: "Stop"; onClicked: studio.stopInput(inputListPanel.slot) }
                ActionButton { text: "Next"; enabled: inputListPanel.transport.index + 1 < inputListPanel.transport.count || inputListPanel.transport.loop; onClicked: studio.stepInput(inputListPanel.slot, 1) }
                CheckBox { text: "Loop list"; checked: inputListPanel.transport.loop; onToggled: studio.setInputLoop(inputListPanel.slot, checked) }
            }
            ActionButton {
                text: "Add files…"; enabled: !!inputListPanel.input
                onClicked: { inputSequenceFiles.appendSlot = inputListPanel.slot; inputSequenceFiles.kind = inputListPanel.transport.kind; inputSequenceFiles.open() }
            }
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: window.dim; text: inputListPanel.transport.kind === "images" ? "Choose an image and set how many seconds it stays on screen. Play advances automatically; pause holds the current image." : "Select the starting item. Play advances through the files. Loop repeats the complete list; Stop returns to the first item." }
            InputTimeline { slot: inputListPanel.slot; Layout.fillWidth: true }
            Label { text: "Playlist timeline · click to cue a clip; use the seek bar for its position"; color: window.dim }
            Flickable {
                id: listTimeline
                Layout.fillWidth: true; Layout.preferredHeight: 74; clip: true
                contentWidth: Math.max(width, timelineClips.width); contentHeight: height
                ScrollBar.horizontal: ScrollBar {}
                Row {
                    id: timelineClips; spacing: 2
                    Repeater {
                        model: inputListPanel.transport.items || []
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            width: Math.max(100, Math.min(1200, Math.max(0, modelData.durationMs) / 1000 * 12)); height: 56; radius: 4
                            color: index === inputListPanel.transport.index ? "#315a48" : "#29332f"
                            border.color: index === inputListPanel.transport.index ? window.green : window.edge
                            Column {
                                anchors.fill: parent; anchors.margins: 6
                                Label { width: parent.width; elide: Text.ElideRight; text: (index + 1) + ". " + modelData.name; font.pixelSize: 11 }
                                Label { text: window.timeLabel(modelData.durationMs); color: window.dim; font.pixelSize: 10 }
                            }
                            Rectangle { width: 2; height: parent.height; color: window.green; visible: index === inputListPanel.transport.index && modelData.durationMs > 0; x: Math.min(parent.width - 2, parent.width * (inputListPanel.transport.positionMs || 0) / Math.max(1, modelData.durationMs)) }
                            MouseArea { anchors.fill: parent; onClicked: studio.seekInputItem(inputListPanel.slot, index) }
                        }
                    }
                }
            }
            ListView {
                Layout.fillWidth: true; Layout.preferredHeight: 340
                clip: true; spacing: 4
                model: inputListPanel.transport.items || []
                ScrollBar.vertical: ScrollBar {}
                delegate: RowLayout {
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: 44
                    Button {
                        Layout.fillWidth: true
                        text: (index === inputListPanel.transport.index ? "▶ " : "") + (index + 1) + ". " + modelData.name
                        highlighted: index === inputListPanel.transport.index
                        onClicked: studio.seekInputItem(inputListPanel.slot, index)
                    }
                    SpinBox {
                        visible: inputListPanel.transport.kind === "images"
                        from: 1; to: 3600; editable: true; value: modelData.seconds
                        Accessible.name: "Seconds for " + modelData.name
                        onValueModified: studio.setImageSeconds(inputListPanel.slot, index, value)
                    }
                    Label { visible: inputListPanel.transport.kind === "images"; text: "s"; color: window.dim }
                    InputButton { text: "↑"; hint: "Move up"; enabled: index > 0; onClicked: studio.moveSequenceItem(inputListPanel.slot, index, -1) }
                    InputButton { text: "↓"; hint: "Move down"; enabled: index + 1 < inputListPanel.transport.count; onClicked: studio.moveSequenceItem(inputListPanel.slot, index, 1) }
                    InputButton { text: "×"; hint: "Remove from list"; enabled: inputListPanel.transport.count > 1; onClicked: studio.removeSequenceItem(inputListPanel.slot, index) }
                }
            }
        }
    }

    Dialog {
        id: audioCaptureDialog
        anchors.centerIn: parent
        title: "Add audio input"
        width: 520
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: audioDeviceChoice.model = ["Default audio input"].concat(studio.cameraAudioDevices().slice(1))
        onAccepted: {
            const slot = studio.addAudioCapture(systemAudio.checked ? -1 : audioDeviceChoice.currentIndex)
            if (slot >= 0) { window.chooseMedia(slot); micDialog.open() }
        }
        contentItem: ColumnLayout {
            Label { text: "Microphone, line input or audio interface" }
            ComboBox { id: audioDeviceChoice; Layout.fillWidth: true; enabled: !systemAudio.checked }
            CheckBox { id: systemAudio; visible: Qt.platform.os === "windows"; text: "Capture system audio instead" }
            Label {
                Layout.fillWidth: true; wrapMode: Text.WordWrap; color: window.dim
                text: "Audio plays independently of Preview / Program. Use its mixer channel to adjust or mute it."
            }
        }
    }

    ToolPanel {
        id: commentDesk
        objectName: "liveforgePublicComments"
        title: "Public comments"
        width: 600; height: 390
        minimumWidth: 440; minimumHeight: 290
        readonly property var selected: studio.publicComments[commentList.currentIndex] || null

        panelContent: ColumnLayout {
            spacing: 8
            Label {
                visible: commentList.count === 0
                text: "No comments are waiting for review."
                color: window.dim
            }
            ListView {
                id: commentList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: studio.publicComments
                delegate: ItemDelegate {
                    id: entry
                    required property int index
                    required property var modelData
                    width: ListView.view.width
                    highlighted: ListView.isCurrentItem
                    Accessible.name: modelData.author + ": " + modelData.text
                    onClicked: commentList.currentIndex = index
                    contentItem: Column {
                        spacing: 3
                        Label {
                            width: parent.width
                            text: entry.modelData.author + " · " + entry.modelData.provider
                            textFormat: Text.PlainText
                            font.bold: true
                            elide: Text.ElideRight
                        }
                        Label {
                            width: parent.width
                            text: entry.modelData.text
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
            RowLayout {
                Label { text: "Overlay channel" }
                SpinBox {
                    id: commentOverlay
                    from: 1; to: studio.overlayChannels.length
                    Accessible.name: "Overlay channel"
                }
                Item { Layout.fillWidth: true }
                ActionButton {
                    text: "Remove"
                    enabled: !!commentDesk.selected
                    onClicked: studio.removePublicComment(commentDesk.selected.key)
                }
                ActionButton {
                    text: "Approve for preview"
                    accent: true
                    enabled: !!commentDesk.selected
                    onClicked: {
                        const slot = commentOverlay.value - 1
                        if (studio.approvePublicComment(commentDesk.selected.key, slot)) {
                            commentDesk.close()
                            overlayDesk.slot = slot
                            overlayDesk.open()
                            studio.previewOverlay(slot)
                        }
                    }
                }
            }
        }
    }

    ToolPanel {
        id: inputCanvasPanel
        objectName: "liveforgeInputCanvas"
        title: "Input viewer and layers · " + studio.inputName(slot)
        width: 1120; height: 790
        minimumWidth: 860; minimumHeight: 600
        property int slot: 0
        property int selectedLayer: 0
        property bool editing: true
        property bool showSafeAreas: false
        property bool cameraControls: false
        property bool cameraAtHome: true
        readonly property var layers: studio.inputCanvases[String(slot)] || [{source: slot, x: 0, y: 0, scale: 100, opacity: 100, left: 0, right: 0, top: 0, bottom: 0, visible: true}]
        readonly property var selected: layers[Math.min(selectedLayer, layers.length - 1)] || {}
        readonly property var sources: window.switcherSources.filter(input => input.slot !== slot && !input.audioOnly && input.available !== false)
        function change(key, value) { const patch = {}; patch[key] = value; studio.editInputLayer(slot, selectedLayer, patch) }
        onVisibleChanged: { if (visible) { canvasPicture.clearThumbnail(); studio.watchInput(slot) } else studio.watchInput(-1) }
        onSlotChanged: if (visible) { canvasPicture.clearThumbnail(); studio.watchInput(slot) }
        Connections { target: studio; function onInputCanvasesChanged() { if (inputCanvasPanel.visible) studio.watchInput(inputCanvasPanel.slot) } }
        panelContent: ColumnLayout {
            spacing: 8
            RowLayout {
                Label { text: studio.inputName(inputCanvasPanel.slot); font.bold: true; Layout.fillWidth: true }
                CheckBox { text: "Edit layers"; checked: inputCanvasPanel.editing; onToggled: inputCanvasPanel.editing = checked }
                CheckBox { text: "Virtual camera"; checked: inputCanvasPanel.cameraControls; onToggled: inputCanvasPanel.cameraControls = checked }
                SafeAreaSwitch { checked: inputCanvasPanel.showSafeAreas; onToggled: inputCanvasPanel.showSafeAreas = checked }
                ActionButton { text: "Full screen"; onClicked: inputCanvasPanel.visibility === Window.FullScreen ? inputCanvasPanel.showNormal() : inputCanvasPanel.showFullScreen() }
            }
            Rectangle {
                id: canvasStage
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: Math.min(inputCanvasPanel.width - 24, Math.max(220, inputCanvasPanel.height
                    - (inputCanvasPanel.editing ? 420 : 90) - (inputCanvasPanel.cameraControls ? 110 : 0)) * 16 / 9)
                Layout.preferredHeight: width * 9 / 16
                color: "#080b0a"; clip: true
                VideoMonitor { id: canvasPicture; thumbnail: true; showTransparency: true; anchors.fill: parent }
                SafeAreaGuides { anchors.fill: parent; visible: inputCanvasPanel.showSafeAreas }
                Timer {
                    interval: 50; repeat: true; running: inputCanvasPanel.visible
                    onTriggered: {
                        canvasPicture.refreshInput(inputCanvasPanel.slot)
                        inputCanvasPanel.cameraAtHome = studio.inputCameraAtHome(inputCanvasPanel.slot)
                    }
                }
                Rectangle {
                    id: selectedBounds
                    visible: inputCanvasPanel.editing && inputCanvasPanel.cameraAtHome
                    color: "transparent"; border.color: window.green; border.width: 2
                    x: canvasStage.width * ((inputCanvasPanel.selected.x || 0) + (inputCanvasPanel.selected.left || 0) * (inputCanvasPanel.selected.scale || 100) / 100) / 100
                    y: canvasStage.height * ((inputCanvasPanel.selected.y || 0) + (inputCanvasPanel.selected.top || 0) * (inputCanvasPanel.selected.scale || 100) / 100) / 100
                    width: canvasStage.width * (inputCanvasPanel.selected.scale || 100) / 100 * (1 - ((inputCanvasPanel.selected.left || 0) + (inputCanvasPanel.selected.right || 0)) / 100)
                    height: canvasStage.height * (inputCanvasPanel.selected.scale || 100) / 100 * (1 - ((inputCanvasPanel.selected.top || 0) + (inputCanvasPanel.selected.bottom || 0)) / 100)
                    MouseArea {
                        anchors.fill: parent; cursorShape: Qt.SizeAllCursor
                        property point origin; property real startX; property real startY
                        onPressed: mouse => { origin = mapToItem(canvasStage, mouse.x, mouse.y); startX = inputCanvasPanel.selected.x || 0; startY = inputCanvasPanel.selected.y || 0 }
                        onPositionChanged: mouse => {
                            if (!pressed) return
                            const p = mapToItem(canvasStage, mouse.x, mouse.y)
                            studio.editInputLayer(inputCanvasPanel.slot, inputCanvasPanel.selectedLayer, {x: Math.max(-200, Math.min(400, startX + (p.x-origin.x) / canvasStage.width * 100)), y: Math.max(-200, Math.min(400, startY + (p.y-origin.y) / canvasStage.height * 100))})
                        }
                    }
                    Repeater {
                        model: ["left", "right", "top", "bottom"]
                        delegate: Rectangle {
                            required property string modelData
                            readonly property bool horizontal: modelData === "left" || modelData === "right"
                            width: horizontal ? 10 : 22
                            height: horizontal ? 22 : 10
                            x: modelData === "left" ? 0 : modelData === "right" ? parent.width - width : (parent.width - width) / 2
                            y: modelData === "top" ? 0 : modelData === "bottom" ? parent.height - height : (parent.height - height) / 2
                            color: window.green
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: parent.horizontal ? Qt.SizeHorCursor : Qt.SizeVerCursor
                                property point origin
                                property real initial
                                onPressed: mouse => {
                                    origin = mapToItem(canvasStage, mouse.x, mouse.y)
                                    initial = inputCanvasPanel.selected[modelData] || 0
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed) return
                                    const p = mapToItem(canvasStage, mouse.x, mouse.y)
                                    const delta = parent.horizontal ? (p.x-origin.x)/canvasStage.width : (p.y-origin.y)/canvasStage.height
                                    const opposite = {left:"right", right:"left", top:"bottom", bottom:"top"}[modelData]
                                    const direction = modelData === "right" || modelData === "bottom" ? -1 : 1
                                    const value = initial + direction * delta * 10000 / inputCanvasPanel.selected.scale
                                    inputCanvasPanel.change(modelData, Math.max(0, Math.min(95 - (inputCanvasPanel.selected[opposite] || 0), value)))
                                }
                            }
                        }
                    }
                    Rectangle {
                        anchors.right: parent.right; anchors.bottom: parent.bottom; width: 18; height: 18; color: window.green
                        MouseArea {
                            anchors.fill: parent; cursorShape: Qt.SizeFDiagCursor
                            property point origin; property real startScale
                            onPressed: mouse => { origin = mapToItem(canvasStage, mouse.x, mouse.y); startScale = inputCanvasPanel.selected.scale || 100 }
                            onPositionChanged: mouse => {
                                if (!pressed) return
                                const p = mapToItem(canvasStage, mouse.x, mouse.y)
                                const dx = canvasStage.width * (1 - (inputCanvasPanel.selected.right || 0) / 100)
                                const dy = canvasStage.height * (1 - (inputCanvasPanel.selected.bottom || 0) / 100)
                                const delta = ((p.x-origin.x)*dx + (p.y-origin.y)*dy) / (dx*dx + dy*dy)
                                inputCanvasPanel.change("scale", Math.max(1, Math.min(400, startScale + delta*100)))
                            }
                        }
                    }
                }
            }
            InputTimeline { slot: inputCanvasPanel.slot; Layout.fillWidth: true; visible: !!transport.available }
            GridLayout {
                visible: inputCanvasPanel.cameraControls
                columns: 3
                Repeater {
                    model: [
                        {key: "depth", label: "Layer depth (%)", min: 0, max: 100, initial: 0},
                        {key: "cameraPanX", label: "Camera pan X (%)", min: -50, max: 50, initial: 0},
                        {key: "cameraPanY", label: "Camera pan Y (%)", min: -50, max: 50, initial: 0},
                        {key: "cameraZoom", label: "Camera zoom (%)", min: 100, max: 160, initial: 100},
                        {key: "cameraDurationMs", label: "Duration (ms)", min: 250, max: 10000, initial: 1000}
                    ]
                    delegate: RowLayout {
                        required property var modelData
                        readonly property bool layerDepth: modelData.key === "depth"
                        Label { text: modelData.label; color: window.dim }
                        SpinBox {
                            from: modelData.min; to: modelData.max; editable: true
                            stepSize: modelData.key === "cameraDurationMs" ? 250 : 1
                            value: (layerDepth ? inputCanvasPanel.selected : inputCanvasPanel.layers[0])[modelData.key] ?? modelData.initial
                            Accessible.name: modelData.label
                            onValueModified: {
                                const patch = {}
                                patch[modelData.key] = value
                                studio.editInputLayer(inputCanvasPanel.slot, layerDepth ? inputCanvasPanel.selectedLayer : 0, patch)
                            }
                        }
                    }
                }
                RowLayout {
                    ActionButton { text: "Move camera"; onClicked: studio.moveInputCamera(inputCanvasPanel.slot, true) }
                    ActionButton { text: "Return camera"; onClicked: studio.moveInputCamera(inputCanvasPanel.slot, false) }
                }
            }
            RowLayout {
                visible: inputCanvasPanel.editing
                ComboBox {
                    id: layerChoice; Layout.preferredWidth: 240
                    model: inputCanvasPanel.layers.map((layer, i) => i === 0 ? "Base · " + studio.inputName(inputCanvasPanel.slot) : "Layer " + i + " · " + studio.inputName(layer.source))
                    currentIndex: inputCanvasPanel.selectedLayer
                    onActivated: inputCanvasPanel.selectedLayer = currentIndex
                }
                ComboBox { id: canvasSourceChoice; Layout.fillWidth: true; model: inputCanvasPanel.sources; textRole: "name"; valueRole: "slot" }
                ActionButton { text: "Add layer (" + (inputCanvasPanel.layers.length - 1) + "/10)"; enabled: inputCanvasPanel.layers.length < 11 && canvasSourceChoice.currentIndex >= 0; onClicked: { if (studio.editInputLayer(inputCanvasPanel.slot, -1, {source: canvasSourceChoice.currentValue, scale: 35, x: 60, y: 60})) inputCanvasPanel.selectedLayer = inputCanvasPanel.layers.length - 1 } }
                ActionButton { text: "Remove layer"; enabled: inputCanvasPanel.selectedLayer > 0; onClicked: { studio.removeInputLayer(inputCanvasPanel.slot, inputCanvasPanel.selectedLayer); inputCanvasPanel.selectedLayer = Math.max(0, inputCanvasPanel.selectedLayer - 1) } }
            }
            GridLayout {
                visible: inputCanvasPanel.editing; columns: inputCanvasPanel.width < 1020 ? 2 : 4; columnSpacing: 12
                Repeater {
                    model: [{key:"x",label:"X (%)",min:-2000,max:4000}, {key:"y",label:"Y (%)",min:-2000,max:4000}, {key:"scale",label:"Scale (%)",min:10,max:4000}, {key:"opacity",label:"Opacity (%)",min:0,max:1000}, {key:"left",label:"Crop left (%)",min:0,max:950}, {key:"right",label:"Crop right (%)",min:0,max:950}, {key:"top",label:"Crop top (%)",min:0,max:950}, {key:"bottom",label:"Crop bottom (%)",min:0,max:950}, {key:"cornerRadius",label:"Corner radius (%)",min:0,max:500}, {key:"borderWidth",label:"Border width (%)",min:0,max:200}, {key:"shadowOpacity",label:"Shadow opacity (%)",min:0,max:1000}, {key:"shadowX",label:"Shadow X (%)",min:-200,max:200,initial:3}, {key:"shadowY",label:"Shadow Y (%)",min:-200,max:200,initial:3}]
                    delegate: RowLayout {
                        required property var modelData
                        Label { text: modelData.label; Layout.preferredWidth: 112; color: window.dim }
                        SpinBox {
                            Layout.preferredWidth: 134; from: modelData.min; to: modelData.max; editable: true
                            value: Math.round((inputCanvasPanel.selected[modelData.key] ?? modelData.initial ?? 0) * 10)
                            textFromValue: (value, locale) => (value / 10).toLocaleString(locale, 'f', 1)
                            valueFromText: (text, locale) => Math.round(Number.fromLocaleString(locale, text) * 10)
                            validator: DoubleValidator { bottom: -200; top: 400; decimals: 1 }
                            Accessible.name: modelData.label
                            onValueModified: inputCanvasPanel.change(modelData.key, value / 10)
                        }
                    }
                }
            }
            RowLayout {
                visible: inputCanvasPanel.editing
                Label { text: "Border color"; color: window.dim }
                EditorField {
                    Layout.preferredWidth: 104
                    text: inputCanvasPanel.selected.borderColor || "#ffffff"
                    validator: RegularExpressionValidator { regularExpression: /^#[0-9a-fA-F]{6}$/ }
                    Accessible.name: "Border color in hex"
                    onEditingFinished: if (acceptableInput) inputCanvasPanel.change("borderColor", text)
                }
                CheckBox { text: "Layer visible"; checked: inputCanvasPanel.selected.visible !== false; onToggled: inputCanvasPanel.change("visible", checked) }
                ActionButton { text: "Reset layer"; onClicked: studio.editInputLayer(inputCanvasPanel.slot, inputCanvasPanel.selectedLayer, {x:0,y:0,scale:100,opacity:100,left:0,right:0,top:0,bottom:0,visible:true,cornerRadius:0,borderWidth:0,borderColor:"#ffffff",shadowOpacity:0,shadowX:3,shadowY:3,depth:0}) }
                Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: "Drag inside to move, an edge handle to crop, or the corner to resize. Changes apply live."; color: window.dim; font.pixelSize: 11 }
            }
        }
    }

    ToolPanel {
        id: framingPanel
        objectName: "liveforgeInputFraming"
        title: "Zoom and framing"
        width: 620
        property int slot: 0
        property var delayInfo: ({supported: false})
        readonly property var settings: studio.inputFraming[String(slot)] || { zoom: 1, x: 0, y: 0 }
        function refreshDelay() {
            const current = studio.inputVideoDelay(slot)
            if (JSON.stringify(current) !== JSON.stringify(delayInfo))
                delayInfo = current
        }
        onSlotChanged: refreshDelay()
        onVisibleChanged: if (visible) refreshDelay()
        panelContent: ColumnLayout {
            spacing: 12
            Label { text: (window.switcherSources.find(input => input.slot === framingPanel.slot) || {}).name || "Input"; font.bold: true }
            VideoMonitor {
                id: framingPicture; thumbnail: true
                Layout.fillWidth: true; Layout.preferredHeight: 260
                Timer {
                    interval: 150; running: framingPanel.visible; repeat: true
                    onTriggered: {
                        framingPicture.refreshThumbnail(framingPanel.slot)
                        framingPanel.refreshDelay()
                    }
                }
            }
            Label { text: "Applies to this source in Preview, Program and scenes."; color: window.dim }
            RowLayout {
                Label { text: "Zoom"; Layout.preferredWidth: 80 }
                Slider {
                    Layout.fillWidth: true; from: 1; to: 4; value: framingPanel.settings.zoom
                    onMoved: studio.configureInputFraming(framingPanel.slot, value, framingPanel.settings.x, framingPanel.settings.y)
                }
                Label { text: Math.round(framingPanel.settings.zoom * 100) + "%"; Layout.preferredWidth: 45 }
            }
            RowLayout {
                Label { text: "Horizontal"; Layout.preferredWidth: 80 }
                Slider {
                    Layout.fillWidth: true; from: -1; to: 1; value: framingPanel.settings.x; enabled: framingPanel.settings.zoom > 1
                    onMoved: studio.configureInputFraming(framingPanel.slot, framingPanel.settings.zoom, value, framingPanel.settings.y)
                }
            }
            RowLayout {
                Label { text: "Vertical"; Layout.preferredWidth: 80 }
                Slider {
                    Layout.fillWidth: true; from: -1; to: 1; value: framingPanel.settings.y; enabled: framingPanel.settings.zoom > 1
                    onMoved: studio.configureInputFraming(framingPanel.slot, framingPanel.settings.zoom, framingPanel.settings.x, value)
                }
                ActionButton { text: "Reset"; onClicked: studio.configureInputFraming(framingPanel.slot, 1, 0, 0) }
            }
            RowLayout {
                visible: framingPanel.delayInfo.supported
                Label { text: "Video delay (ms)" }
                SpinBox {
                    from: 0; to: framingPanel.delayInfo.limitMs || 0; stepSize: 10; editable: true
                    value: framingPanel.delayInfo.delayMs || 0
                    onValueModified: {
                        studio.configureInputVideoDelay(framingPanel.slot, value)
                        framingPanel.refreshDelay()
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: {
                        const info = framingPanel.delayInfo
                        if (!info.delayMs) return "Audio and source ISO use live timing."
                        if (info.memoryLimited) return "Video delay memory limit reached."
                        const state = info.ready ? "Delayed video ready" : "Buffering delayed video"
                        return info.historyLosses ? state + " · History lost " + info.historyLosses + " time(s)" : state
                    }
                    color: framingPanel.delayInfo.memoryLimited ? window.red : window.dim
                }
            }
        }
    }

    ToolPanel {
        id: documentPanel
        objectName: "liveforgeDocumentPages"
        title: "Document pages"
        width: 560
        property int slot: -1
        readonly property var input: studio.mediaInputs.find(entry => entry.slot === slot && entry.document)
        panelContent: ColumnLayout {
            VideoMonitor {
                id: documentPicture; thumbnail: true
                Layout.fillWidth: true; Layout.preferredHeight: 280
                Timer { interval: 150; running: documentPanel.visible; repeat: true; onTriggered: documentPicture.refreshThumbnail(documentPanel.slot) }
            }
            RowLayout {
                enabled: documentPanel.input?.documentPages > 0 && !documentPanel.input?.documentRendering
                ActionButton {
                    text: "Previous"
                    enabled: documentPanel.input?.documentPage > 0
                    onClicked: studio.selectDocumentPage(documentPanel.slot, documentPanel.input.documentPage - 1)
                }
                SpinBox {
                    from: 1; to: Math.max(1, documentPanel.input?.documentPages || 0); editable: true
                    value: (documentPanel.input?.documentPage || 0) + 1
                    Accessible.name: "Document page"
                    onValueModified: studio.selectDocumentPage(documentPanel.slot, value - 1)
                }
                Label { text: "of " + (documentPanel.input?.documentPages || 0) }
                ActionButton {
                    text: "Next"
                    enabled: (documentPanel.input?.documentPage || 0) + 1 < (documentPanel.input?.documentPages || 0)
                    onClicked: studio.selectDocumentPage(documentPanel.slot, documentPanel.input.documentPage + 1)
                }
            }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap
                text: documentPanel.input?.error || (documentPanel.input?.documentRendering ? "Rendering page…" : (documentPanel.input?.name || "Source unavailable"))
                color: documentPanel.input?.error ? window.red : window.dim
            }
        }
    }

    FileDialog {
        id: browserDataFile
        title: "Load graphics data"
        nameFilters: ["JSON data (*.json)"]
        property string inputId: ""
        onAccepted: studio.loadWebInputData(inputId, selectedFile)
    }

    FileDialog {
        id: browserFeedFile
        title: "Choose a graphics data file"
        nameFilters: ["Graphics data (*.json *.csv)"]
        onAccepted: {
            browserFeedAddress.text = selectedFile.toString()
            browserFeedFormat.currentIndex = /\.csv$/i.test(browserFeedAddress.text) ? 1 : 0
        }
    }

    Dialog {
        id: browserFeedDialog
        parent: browserPanel.contentItem
        anchors.centerIn: parent
        width: Math.min(540, parent.width - 24)
        title: "Link a graphics data feed"
        modal: true
        property string inputId: ""
        property bool invalid: false
        contentItem: ColumnLayout {
            RowLayout {
                TextField {
                    id: browserFeedAddress
                    Layout.fillWidth: true
                    Accessible.name: "Graphics data feed address"
                    placeholderText: "HTTP or HTTPS address"
                    maximumLength: 2048
                    selectByMouse: true
                    onTextEdited: browserFeedDialog.invalid = false
                }
                Button { text: "Choose file…"; onClicked: browserFeedFile.open() }
            }
            ComboBox { id: browserFeedFormat; Accessible.name: "Graphics data format"; model: ["JSON", "CSV"] }
            TextField {
                id: browserFeedMapping
                Layout.fillWidth: true
                Accessible.name: "Graphics field mapping"
                placeholderText: "Optional mapping, e.g. {\"homeScore\":\"/scores/home\"}"
                maximumLength: 16384
                selectByMouse: true
                onTextEdited: browserFeedDialog.invalid = false
            }
            Label { text: "Updates reach this graphic while it is on air." }
            Label {
                Layout.fillWidth: true
                color: window.red
                wrapMode: Text.Wrap
                visible: browserFeedDialog.invalid
                text: studio.notice || "Could not link the graphics data feed."
            }
        }
        footer: DialogButtonBox {
            Button { text: "Cancel"; onClicked: browserFeedDialog.close() }
            Button {
                text: "Link"
                enabled: browserFeedAddress.text.trim().length > 0
                onClicked: {
                    if (studio.linkWebInputData(browserFeedDialog.inputId, browserFeedAddress.text,
                                                browserFeedFormat.currentIndex === 1, browserFeedMapping.text))
                        browserFeedDialog.close()
                    else
                        browserFeedDialog.invalid = true
                }
            }
        }
    }

    ToolPanel {
        id: browserPanel
        objectName: "liveforgeBrowserInteraction"
        title: "Interact with page"
        width: 1010; height: 710
        property int slot: -1
        readonly property var input: studio.mediaInputs.find(entry => entry.slot === slot)
        onSlotChanged: { browserPicture.clearThumbnail(); pageZoom.currentIndex = 2 }
        function send(event: var) { studio.browserInput(slot, event) }
        function modifiers(value: int): int {
            return ((value & Qt.AltModifier) ? 1 : 0) | ((value & Qt.ControlModifier) ? 2 : 0)
                 | ((value & Qt.MetaModifier) ? 4 : 0) | ((value & Qt.ShiftModifier) ? 8 : 0)
        }
        function keyEvent(event: var, up: bool) {
            const special = { [Qt.Key_Backspace]: ["Backspace", 8], [Qt.Key_Tab]: ["Tab", 9],
                [Qt.Key_Return]: ["Enter", 13], [Qt.Key_Enter]: ["Enter", 13], [Qt.Key_Escape]: ["Escape", 27],
                [Qt.Key_Left]: ["ArrowLeft", 37], [Qt.Key_Up]: ["ArrowUp", 38], [Qt.Key_Right]: ["ArrowRight", 39],
                [Qt.Key_Down]: ["ArrowDown", 40], [Qt.Key_Delete]: ["Delete", 46], [Qt.Key_Home]: ["Home", 36],
                [Qt.Key_End]: ["End", 35], [Qt.Key_PageUp]: ["PageUp", 33], [Qt.Key_PageDown]: ["PageDown", 34] }
            const key = special[event.key]
            if (key || (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)))
                send({ type: "key", key: key ? key[0] : event.text, code: key ? key[1] : event.key & 255,
                       up: up, modifiers: modifiers(event.modifiers) })
            else if (!up && event.text.length)
                send({ type: "text", text: event.text })
            event.accepted = true
        }
        panelContent: ColumnLayout {
            spacing: 8
            Label { Layout.fillWidth: true; elide: Text.ElideMiddle; text: browserPanel.input ? browserPanel.input.name + " · " + browserPanel.input.state : "Input removed" }
            RowLayout {
                Label { text: "Page zoom" }
                ComboBox {
                    id: pageZoom; model: ["50%", "75%", "100%", "125%", "150%", "200%", "300%"]
                    currentIndex: 2
                    onActivated: browserPanel.send({ type: "zoom", value: [0.5, 0.75, 1, 1.25, 1.5, 2, 3][currentIndex] })
                }
                ActionButton { text: "Reload"; enabled: !!browserPanel.input; onClicked: { pageZoom.currentIndex = 2; studio.reloadWebInput(browserPanel.slot) } }
                ActionButton {
                    text: "Load JSON…"
                    visible: browserPanel.input?.localHtml ?? false
                    enabled: !browserPanel.input?.replacing
                    onClicked: {
                        browserDataFile.inputId = browserPanel.input.id
                        browserDataFile.open()
                    }
                }
                ActionButton {
                    text: "Clear data"
                    visible: browserPanel.input?.hasWebData ?? false
                    enabled: !browserPanel.input?.replacing
                    onClicked: studio.loadWebInputData(browserPanel.input.id, "")
                }
                ActionButton {
                    text: "Link data feed…"
                    visible: browserPanel.input?.localHtml ?? false
                    enabled: !browserPanel.input?.replacing
                    onClicked: {
                        browserFeedDialog.inputId = browserPanel.input.id
                        browserFeedDialog.invalid = false
                        browserFeedAddress.text = ""
                        browserFeedMapping.text = ""
                        browserFeedFormat.currentIndex = 0
                        browserFeedDialog.open()
                    }
                }
                ActionButton {
                    text: "Start feed"
                    visible: browserPanel.input?.webDataPaused ?? false
                    enabled: !browserPanel.input?.replacing
                    onClicked: studio.startWebInputData(browserPanel.slot)
                }
                ActionButton { text: "Frame output…"; onClicked: { framingPanel.slot = browserPanel.slot; framingPanel.open() } }
                Item { Layout.fillWidth: true }
            }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: browserPanel.input?.webDataStatus || ""
                color: window.dim
            }
            Item {
                id: browserSurface
                Layout.fillWidth: true; Layout.preferredHeight: width * 9 / 16
                focus: true
                enabled: !!browserPanel.input && browserPanel.input.loaded
                Keys.onShortcutOverride: event => event.accepted = true
                Keys.onPressed: event => browserPanel.keyEvent(event, false)
                Keys.onReleased: event => browserPanel.keyEvent(event, true)
                VideoMonitor { id: browserPicture; anchors.fill: parent; thumbnail: true }
                Label { anchors.centerIn: parent; visible: !browserPicture.hasPicture; text: "Waiting for page…" }
                MouseArea {
                    anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
                    function dispatch(kind: string, event: var) {
                        browserPanel.send({ type: kind, x: event.x * 960 / width, y: event.y * 540 / height,
                            button: event.button === Qt.RightButton ? "right" : event.button === Qt.MiddleButton ? "middle" : "left",
                            buttons: event.buttons, modifiers: browserPanel.modifiers(event.modifiers) })
                    }
                    onPressed: mouse => { browserSurface.forceActiveFocus(); dispatch("mousePressed", mouse) }
                    onReleased: mouse => dispatch("mouseReleased", mouse)
                    onPositionChanged: mouse => dispatch("mouseMoved", mouse)
                    onWheel: wheel => {
                        browserPanel.send({ type: "mouseWheel", x: wheel.x * 960 / width, y: wheel.y * 540 / height,
                            deltaX: -wheel.angleDelta.x, deltaY: -wheel.angleDelta.y, modifiers: browserPanel.modifiers(wheel.modifiers) })
                        wheel.accepted = true
                    }
                }
                Timer { interval: 125; running: browserPanel.visible; repeat: true; onTriggered: browserPicture.refreshBrowser(browserPanel.slot) }
            }
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: window.dim; text: "Click the page to type, drag or scroll. Changes also appear on air. Page zoom reflows the page; framing crops the output." }
        }
    }

    ToolPanel {
        id: processingPanel
        objectName: "liveforgeAudioProcessing"
        width: 720
        minimumWidth: 640
        title: "Audio processing — " + channelName
        property int slot: -100
        property string channelName: "Master"
        property var draft: ({})
        property url pluginBundle: ""
        FolderDialog {
            id: pluginFolder
            title: "Select an installed LV2 bundle"
            onAccepted: processingPanel.pluginBundle = selectedFolder
        }
        readonly property var reduction: studio.audioProcessingReduction[String(slot)] || ({})
        function editChannel(source, name) {
            slot = source
            channelName = name
            reload()
            open()
        }
        function reload() {
            draft = Object.assign({}, (studio.audioSettings[String(slot)] || {}).processing || {})
        }
        function change(key, value) {
            const next = Object.assign({}, draft)
            next[key] = value
            draft = next
        }
        component Parameter: RowLayout {
            id: parameter
            property string field
            property string caption
            property real low: 0
            property real high: 100
            property real factor: 1
            Layout.fillWidth: true
            Label { text: parameter.caption; Layout.fillWidth: true }
            SpinBox {
                Layout.preferredWidth: 150
                from: Math.round(parameter.low * parameter.factor)
                to: Math.round(parameter.high * parameter.factor)
                value: Math.round((processingPanel.draft[parameter.field] || 0) * parameter.factor)
                editable: true
                textFromValue: function(value, locale) { return Number(value / parameter.factor).toLocaleString(locale, 'f', parameter.factor > 1 ? 1 : 0) }
                valueFromText: function(text, locale) { return Math.round(Number.fromLocaleString(locale, text) * parameter.factor) }
                Accessible.name: parameter.caption
                onValueModified: processingPanel.change(parameter.field, value / parameter.factor)
            }
        }
        panelContent: ColumnLayout {
            spacing: 8
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: processingPanel.slot === -100 ? "Master processing follows the master fader and feeds Program recording and streaming." : "Source processing precedes the fader and feeds Program, Aux 1 and guest returns. Source ISO recordings remain unprocessed."; color: window.dim }
            CheckBox { text: "Bypass built-in processing"; checked: processingPanel.draft.bypass === true; onToggled: processingPanel.change("bypass", checked) }
            CheckBox { text: "Three-band parametric EQ"; checked: processingPanel.draft.eqEnabled === true; onToggled: processingPanel.change("eqEnabled", checked) }
            Repeater {
                model: 3
                delegate: ColumnLayout {
                    required property int index
                    readonly property string prefix: "eq" + (index + 1)
                    Layout.fillWidth: true
                    enabled: processingPanel.draft.eqEnabled === true
                    Parameter { field: parent.prefix + "Hz"; caption: "Band " + (parent.index + 1) + " frequency (Hz)"; low: 20; high: 20000 }
                    RowLayout {
                        Parameter { field: parent.parent.prefix + "Db"; caption: "Gain (dB)"; low: -18; high: 18; factor: 10 }
                        Parameter { field: parent.parent.prefix + "Q"; caption: "Q"; low: 0.1; high: 10; factor: 10 }
                    }
                }
            }
            CheckBox { text: "Gate"; checked: processingPanel.draft.gateEnabled === true; onToggled: processingPanel.change("gateEnabled", checked) }
            RowLayout {
                enabled: processingPanel.draft.gateEnabled === true
                Parameter { field: "gateThresholdDb"; caption: "Threshold (dBFS)"; low: -90; high: -6 }
                Parameter { field: "gateReleaseMs"; caption: "Release (ms)"; low: 10; high: 2000 }
            }
            CheckBox { text: "Stereo-linked compressor"; checked: processingPanel.draft.compressorEnabled === true; onToggled: processingPanel.change("compressorEnabled", checked) }
            GridLayout {
                columns: 2
                enabled: processingPanel.draft.compressorEnabled === true
                Parameter { field: "thresholdDb"; caption: "Threshold (dBFS)"; low: -60; high: 0 }
                Parameter { field: "ratio"; caption: "Ratio (:1)"; low: 1; high: 20; factor: 10 }
                Parameter { field: "attackMs"; caption: "Attack (ms)"; low: 0.1; high: 200; factor: 10 }
                Parameter { field: "releaseMs"; caption: "Release (ms)"; low: 10; high: 2000 }
                Parameter { field: "makeupDb"; caption: "Makeup (dB)"; low: 0; high: 24; factor: 10 }
            }
            CheckBox { text: "Sample-peak limiter"; checked: processingPanel.draft.limiterEnabled === true; onToggled: processingPanel.change("limiterEnabled", checked) }
            RowLayout {
                enabled: processingPanel.draft.limiterEnabled === true
                Parameter { field: "ceilingDb"; caption: "Ceiling (dBFS)"; low: -24; high: 0; factor: 10 }
                Parameter { field: "limiterReleaseMs"; caption: "Release (ms)"; low: 10; high: 2000 }
            }
            Label { text: "Gain reduction · Gate " + Number(processingPanel.reduction.gate || 0).toFixed(1) + " dB · Compressor " + Number(processingPanel.reduction.compressor || 0).toFixed(1) + " dB · Limiter " + Number(processingPanel.reduction.limiter || 0).toFixed(1) + " dB" }
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: window.dim; text: "Apply changes to hear them live. Gate: 2 ms attack / 50 ms hold. The limiter controls sample peaks; encoded and inter-sample peaks still require headroom." }
            RowLayout {
                ActionButton { text: "Reload saved controls"; onClicked: processingPanel.reload() }
                Item { Layout.fillWidth: true }
                ActionButton { objectName: "liveforgeApplyProcessing"; text: "Apply processing"; accent: true; onClicked: { if (studio.configureAudioProcessing(processingPanel.slot, processingPanel.draft)) processingPanel.reload() } }
            }
            ColumnLayout {
                visible: processingPanel.slot === -100 && studio.audioPluginAvailable
                Layout.fillWidth: true
                Label { text: "Master LV2 effect" }
                RowLayout {
                    Layout.fillWidth: true
                    ActionButton { text: "Choose bundle…"; onClicked: pluginFolder.open() }
                    Label {
                        Layout.fillWidth: true
                        text: processingPanel.pluginBundle.toString()
                        elide: Text.ElideMiddle
                        textFormat: Text.PlainText
                    }
                }
                TextField {
                    id: pluginUri
                    Layout.fillWidth: true
                    placeholderText: "Plugin URI"
                    Accessible.name: "LV2 plugin URI"
                }
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: studio.audioPluginStatus; Layout.fillWidth: true; wrapMode: Text.WordWrap }
                    ActionButton {
                        text: "Start effect"
                        enabled: processingPanel.pluginBundle.toString().length > 0 && pluginUri.text.trim().length > 0
                        onClicked: studio.startAudioPlugin(processingPanel.pluginBundle, pluginUri.text)
                    }
                    ActionButton { text: "Stop effect"; onClicked: studio.stopAudioPlugin() }
                }
            }
        }
    }

    ToolPanel {
        id: busOutputPanel
        objectName: "liveforgeBusDeviceOutputs"
        title: "Audio device outputs"
        width: 800
        property var devices: []
        onOpened: devices = studio.busOutputDevices()
        panelContent: ColumnLayout {
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: busOutputPanel.devices.length ? "" : "No audio output devices detected"
                }
                ActionButton {
                    compact: true
                    text: "Refresh devices"
                    onClicked: busOutputPanel.devices = studio.busOutputDevices()
                }
            }
            Repeater {
                model: studio.audioBusNames.length
                delegate: RowLayout {
                    id: outputRow
                    required property int index
                    readonly property var route: studio.busDeviceRoutes[index]
                    Layout.fillWidth: true
                    Label {
                        Layout.preferredWidth: 120
                        text: studio.audioBusNames[outputRow.index]
                        elide: Text.ElideRight
                    }
                    Repeater {
                        model: ["L→L", "R→L", "L→R", "R→R"]
                        delegate: CheckBox {
                            required property int index
                            required property string modelData
                            text: modelData
                            spacing: 2
                            leftPadding: 2
                            rightPadding: 2
                            checked: (studio.audioBusChannelMatrices[outputRow.index] & (1 << index)) !== 0
                            Accessible.name: studio.audioBusNames[outputRow.index] + " · " + modelData
                            onToggled: studio.setAudioBusChannelRoute(outputRow.index, index, checked)
                        }
                    }
                    ComboBox {
                        id: selectedDevice
                        Layout.fillWidth: true
                        visible: !outputRow.route.active
                        model: busOutputPanel.devices
                        Accessible.name: "Device for " + studio.audioBusNames[outputRow.index]
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: outputRow.route.active
                        text: outputRow.route.device
                        elide: Text.ElideRight
                    }
                    Label { Layout.preferredWidth: 62; text: outputRow.route.state }
                    ActionButton {
                        compact: true
                        Layout.preferredWidth: 72
                        text: outputRow.route.active ? "Stop" : "Send"
                        enabled: outputRow.route.active || selectedDevice.currentIndex >= 0
                        onClicked: {
                            if (outputRow.route.active)
                                studio.stopBusDeviceRoute(outputRow.index)
                            else
                                studio.startBusDeviceRoute(outputRow.index, selectedDevice.currentIndex)
                        }
                    }
                }
            }
        }
    }

    ToolPanel {
        id: audioBusPanel
        objectName: "liveforgeAudioBusManager"
        title: "Audio buses"
        width: 1230
        minimumWidth: 1120
        function renameSelected() {
            const index = selectedAux.currentIndex
            studio.renameAudioBus(index + 1, busName.text)
            selectedAux.currentIndex = index
            busName.clear()
        }
        panelContent: ColumnLayout {
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: selectedAux
                    Layout.preferredWidth: 170
                    model: studio.audioBusNames.slice(1)
                    Accessible.name: "Auxiliary bus"
                }
                EditorField {
                    id: busName
                    Layout.fillWidth: true
                    maximumLength: 48
                    placeholderText: "Rename selected bus"
                    Accessible.name: "Name for selected auxiliary bus"
                    onAccepted: audioBusPanel.renameSelected()
                }
                ActionButton {
                    compact: true
                    text: "Rename"
                    onClicked: audioBusPanel.renameSelected()
                }
                ActionButton {
                    compact: true
                    readonly property bool listening: studio.monitorSource === -3 - selectedAux.currentIndex
                    accent: listening
                    text: listening ? "Stop listening" : "Listen"
                    onClicked: studio.listenToBus(selectedAux.currentIndex + 1)
                }
                ActionButton {
                    compact: true
                    text: "Device outputs…"
                    onClicked: busOutputPanel.open()
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Source"; Layout.fillWidth: true; font.bold: true }
                Label { text: "Program"; Layout.preferredWidth: 88; font.bold: true }
                RowLayout {
                    spacing: 0
                    Repeater {
                        model: studio.audioBusNames.length - 1
                        delegate: Label {
                            required property int index
                            Layout.preferredWidth: 47
                            text: String(index + 1)
                            font.bold: true
                            horizontalAlignment: Text.AlignHCenter
                            HoverHandler { id: busHeaderHover }
                            ToolTip.visible: busHeaderHover.hovered
                            ToolTip.text: studio.audioBusNames[index + 1]
                        }
                    }
                }
                Label {
                    text: studio.audioBusNames[selectedAux.currentIndex + 1] || ""
                    Layout.preferredWidth: 286
                    elide: Text.ElideRight
                    font.bold: true
                }
                RowLayout {
                    spacing: 0
                    Repeater {
                        model: ["L → L", "R → L", "L → R", "R → R"]
                        delegate: Label {
                            required property string modelData
                            Layout.preferredWidth: 52
                            text: modelData
                            font.bold: true
                            horizontalAlignment: Text.AlignHCenter
                        }
                    }
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: window.edge }
            Repeater {
                model: studio.audioChannels.filter(source => source.hasAudio !== false)
                delegate: RowLayout {
                    id: sendRow
                    required property var modelData
                    readonly property var settings: studio.audioSettings[String(modelData.slot)] || ({})
                    readonly property int busIndex: selectedAux.currentIndex
                    readonly property var route: settings.auxiliaryRoutes && busIndex >= 0 ? settings.auxiliaryRoutes[busIndex]
                        : ({ preFader: settings.auxiliaryPreFader === true, level: 1 })
                    readonly property bool busEnabled: busIndex >= 0 && (busIndex === 0
                        ? settings.auxiliary === true
                        : ((settings.extraAuxiliarySends ?? 0) & (1 << (busIndex - 1))) !== 0)
                    Layout.fillWidth: true
                    Label { text: sendRow.modelData.name; elide: Text.ElideRight; Layout.fillWidth: true }
                    CheckBox {
                        Layout.preferredWidth: 88
                        checked: sendRow.settings.program !== false
                        Accessible.name: "Send " + sendRow.modelData.name + " to Program"
                        onToggled: studio.setProgramSend(sendRow.modelData.slot, checked)
                    }
                    RowLayout {
                        spacing: 0
                        Repeater {
                            model: studio.audioBusNames.length - 1
                            delegate: CheckBox {
                                required property int index
                                Layout.preferredWidth: 47
                                leftPadding: 8
                                checked: index === 0 ? sendRow.settings.auxiliary === true
                                    : ((sendRow.settings.extraAuxiliarySends ?? 0) & (1 << (index - 1))) !== 0
                                Accessible.name: "Send " + sendRow.modelData.name + " to " + studio.audioBusNames[index + 1]
                                ToolTip.visible: hovered
                                ToolTip.text: studio.audioBusNames[index + 1]
                                onToggled: studio.setBusSend(sendRow.modelData.slot, index + 1, checked)
                            }
                        }
                    }
                    RowLayout {
                        Layout.preferredWidth: 286
                        Layout.minimumWidth: 286
                        Layout.maximumWidth: 286
                        enabled: sendRow.busEnabled
                        ComboBox {
                            Layout.preferredWidth: 128
                            model: ["Post-fader", "Pre-fader"]
                            currentIndex: sendRow.route.preFader ? 1 : 0
                            Accessible.name: "Fader mode for " + sendRow.modelData.name
                            onActivated: studio.setBusPreFader(sendRow.modelData.slot, sendRow.busIndex + 1, currentIndex === 1)
                        }
                        SpinBox {
                            Layout.fillWidth: true
                            from: 0
                            to: 100
                            value: Math.round(sendRow.route.level * 100)
                            editable: true
                            Accessible.name: "Send level percent for " + sendRow.modelData.name
                            onValueModified: studio.setBusLevel(sendRow.modelData.slot, sendRow.busIndex + 1, value / 100)
                        }
                        Label { text: "%" }
                    }
                    RowLayout {
                        spacing: 0
                        Repeater {
                            model: ["Left to left", "Right to left", "Left to right", "Right to right"]
                            delegate: CheckBox {
                                required property int index
                                required property string modelData
                                Layout.preferredWidth: 52
                                leftPadding: 12
                                checked: ((sendRow.settings.channelMatrix ?? 9) & (1 << index)) !== 0
                                Accessible.name: sendRow.modelData.name + " · " + modelData
                                ToolTip.visible: hovered
                                ToolTip.text: modelData
                                onToggled: studio.setInputChannelRoute(sendRow.modelData.slot, index, checked)
                            }
                        }
                    }
                }
            }
        }
    }

    ToolPanel {
        id: micDialog
        objectName: "liveforgeAudioMixer"
        width: 1140
        title: "Audio mixer"
        minimumWidth: 1080
        readonly property var auxiliaryExclusions: {
            const channels = [{ name: "None", slot: -2 }].concat(studio.audioChannels)
            if (!channels.some(channel => channel.slot === studio.auxiliaryExcludedSource))
                channels.push({ name: "Unavailable source", slot: studio.auxiliaryExcludedSource })
            return channels
        }
        panelContent: ColumnLayout {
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
                    value: studio.masterGain
                    Accessible.name: "Master volume"
                    onMoved: studio.setGain(value)
                }
                Label { text: Math.round(studio.masterGain * 100) + "%"; Layout.preferredWidth: 42 }
                ActionButton { text: "Audio buses…"; onClicked: audioBusPanel.open() }
                ActionButton { text: "Processing..."; onClicked: processingPanel.editChannel(-100, "Master") }
                ActionButton {
                    text: studio.masterMuted ? "Master muted" : "Mute master"
                    live: studio.masterMuted
                    onClicked: studio.masterMuted = !studio.masterMuted
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Repeater {
                    model: [
                        { key: "integrated", name: "Integrated", unit: "LUFS", target: studio.loudnessTarget },
                        { key: "shortTerm", name: "Short-term", unit: "LUFS", target: studio.loudnessTarget },
                        { key: "truePeak", name: "True peak", unit: "dBTP", target: studio.truePeakTarget }
                    ]
                    delegate: ColumnLayout {
                        required property var modelData
                        readonly property var reading: studio.programLoudness[modelData.key]
                        Layout.preferredWidth: 113
                        spacing: 2
                        Label { text: modelData.name; color: window.dim }
                        Label {
                            text: (reading === undefined ? "—" : Number(reading).toFixed(1)) + " " + modelData.unit
                            color: reading !== undefined && reading > modelData.target ? window.red : window.ink
                        }
                    }
                }
                Label { text: "Target LUFS"; color: window.dim }
                SpinBox {
                    from: -36; to: -8
                    value: studio.loudnessTarget
                    editable: true
                    Accessible.name: "Program loudness target in LUFS"
                    onValueModified: studio.loudnessTarget = value
                }
                Label { text: "Peak dBTP"; color: window.dim }
                SpinBox {
                    from: -12; to: 0
                    value: studio.truePeakTarget
                    editable: true
                    Accessible.name: "Program true peak target in dBTP"
                    onValueModified: studio.truePeakTarget = value
                }
                ActionButton { compact: true; text: "Reset meters"; onClicked: studio.resetProgramLoudness() }
                Item { Layout.fillWidth: true }
            }
            RowLayout {
                Label {
                    text: "Program audio delay"
                    Accessible.description: "Audio compensation for recording and streaming"
                }
                SpinBox {
                    from: 0
                    to: 500
                    value: studio.programAudioDelay
                    editable: true
                    enabled: !window.programRecording && !window.backupRecording
                             && window.activeStreams === 0
                    Accessible.name: "Program audio delay in milliseconds"
                    onValueModified: studio.programAudioDelay = value
                }
                Label { text: "ms"; color: window.dim }
                Item { Layout.fillWidth: true }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: window.edge }
            Repeater {
                model: studio.audioChannels
                delegate: RowLayout {
                    id: channel
                    required property var modelData
                    Layout.fillWidth: true
                    enabled: modelData.hasAudio !== false
                    ActionButton { compact: true; text: "FX"; Accessible.name: "Audio processing for " + channel.modelData.name; onClicked: processingPanel.editChannel(channel.modelData.slot, channel.modelData.name) }
                    readonly property string slotKey: String(modelData.slot)
                    readonly property var settings: studio.audioSettings[slotKey] || { gain: 1, muted: false, follow: true }
                    Label {
                        Layout.preferredWidth: 124
                        text: channel.modelData.name + (channel.modelData.hasAudio === false ? " · No audio" : "")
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
                    Label {
                        Layout.preferredWidth: 42
                        text: Math.round(channel.settings.gain * 100) + "%"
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
                        enabled: channel.settings.program !== false
                        checked: channel.settings.follow
                        text: "Follow video"
                        Accessible.name: "Follow video for " + channel.modelData.name
                        onToggled: studio.configureInputAudio(channel.modelData.slot, channel.settings.gain,
                                                              channel.settings.muted, checked)
                    }
                    Item { visible: !channel.modelData.canFollow; Layout.preferredWidth: 150 }
                    CheckBox {
                        Layout.preferredWidth: 100
                        checked: channel.settings.program !== false
                        text: "Program"
                        Accessible.name: "Send " + channel.modelData.name + " to Program"
                        onToggled: studio.setProgramSend(channel.modelData.slot, checked)
                    }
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
                    accent: studio.monitorSource === -3
                    text: (accent ? "Stop listening to " : "Listen to ") + studio.audioBusNames[1]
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
    ToolPanel {
        id: guestReturnsDialog
        objectName: "liveforgeGuestReturns"
        width: Math.min(790, window.width - 40)
        title: "Guest returns"
        property var outputs: []
        onOpened: outputs = studio.guestReturnOutputs()
        panelContent: ColumnLayout {
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: "Returns use the sources sent to Aux 1. Exclude the guest’s audio and any separate screen-share audio from their return."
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
                        Layout.preferredWidth: 180
                        visible: !guestRow.route.active
                        textRole: "name"
                        valueRole: "slot"
                        model: [{ name: "Guest audio…", slot: -2 }]
                            .concat(studio.audioChannels.filter(source => source.hasAudio !== false))
                        onModelChanged: currentIndex = 0
                        Accessible.name: "Source excluded from guest " + (guestRow.index + 1)
                    }
                    ComboBox {
                        id: guestShareAudio
                        Layout.fillWidth: true
                        Layout.preferredWidth: 180
                        textRole: "name"
                        valueRole: "slot"
                        model: [{ name: "Share audio…", slot: -2 }]
                            .concat(studio.audioChannels.filter(source => source.hasAudio === true
                                && source.slot !== (guestRow.route.active ? guestRow.route.guestSlot
                                                                         : guestSource.currentValue)))
                        onModelChanged: currentIndex = guestRow.route.active
                            ? Math.max(0, indexOfValue(guestRow.route.shareAudioSlot)) : 0
                        onActivated: {
                            if (guestRow.route.active && !studio.setGuestReturnShareAudio(guestRow.index, currentValue))
                                currentIndex = Math.max(0, indexOfValue(guestRow.route.shareAudioSlot))
                        }
                        Accessible.name: "Optional screen-share audio excluded from guest " + (guestRow.index + 1)
                    }
                    ComboBox {
                        id: guestOutput
                        Layout.fillWidth: true
                        Layout.preferredWidth: 180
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
                                                        guestOutput.currentIndex - 1,
                                                        guestShareAudio.currentValue ?? -2)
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
        id: ndiOutputDialog
        anchors.centerIn: parent
        width: Math.min(460, window.width - 40)
        title: "NDI output"
        readonly property var routes: [{name: "Program", index: -1}].concat(studio.internalRoutes
            .map((route, index) => ({name: route.name, index: index, available: route.available}))
            .filter(route => route.available))
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: ndiOutputName.forceActiveFocus()
        onAccepted: studio.startNdiOutput(ndiOutputName.text, ndiOutputBus.currentIndex, ndiOutputRoute.currentValue)
        Binding {
            target: ndiOutputDialog.standardButton(Dialog.Ok)
            property: "enabled"
            value: ndiOutputName.text.trim().length > 0 && ndiOutputRoute.currentIndex >= 0
                   && (ndiOutputRoute.currentValue >= 0 || ndiOutputBus.currentIndex >= 0)
        }
        contentItem: ColumnLayout {
            Label { text: "Sender name" }
            EditorField {
                id: ndiOutputName
                Layout.fillWidth: true
                maximumLength: 80
                text: "LiveForge Program"
                Accessible.name: "NDI sender name"
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Source" }
                ComboBox {
                    id: ndiOutputRoute
                    Layout.fillWidth: true
                    model: ndiOutputDialog.routes
                    textRole: "name"
                    valueRole: "index"
                    Accessible.name: "NDI output source"
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: ndiOutputRoute.currentValue === -1
                Label { text: "Audio bus" }
                ComboBox {
                    id: ndiOutputBus
                    Layout.fillWidth: true
                    model: studio.audioBusNames
                    Accessible.name: "NDI audio bus"
                }
            }
        }
    }
    Dialog {
        id: deckLinkDialog
        anchors.centerIn: parent
        width: Math.min(460, window.width - 40)
        title: "DeckLink Program output"
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            deckLinkChoice.model = studio.deckLinkOutputs()
            deckLinkChoice.currentIndex = -1
        }
        onAccepted: studio.startDeckLinkOutput(deckLinkChoice.currentValue)
        Binding {
            target: deckLinkDialog.standardButton(Dialog.Ok)
            property: "enabled"
            value: deckLinkChoice.currentIndex >= 0
        }
        contentItem: ColumnLayout {
            ComboBox {
                id: deckLinkChoice
                Layout.fillWidth: true
                enabled: count > 0
                textRole: "label"
                valueRole: "id"
                displayText: currentIndex >= 0 ? currentText : "Select an output"
                Accessible.name: "DeckLink output"
            }
            Label {
                Layout.fillWidth: true
                text: deckLinkChoice.count > 0
                      ? "Sends Program at the studio frame rate with stereo audio."
                      : "No compatible DeckLink output detected. Check the card and Desktop Video driver."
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
                model: studio.audioBusNames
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
            RecordingBusTracks {
                id: backupRecordBuses
                Layout.fillWidth: true
                excludedBus: backupAudio.currentIndex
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
            if (backupAudio.currentIndex === 1) {
                studio.auxiliaryClip = backupClip.checked
                studio.auxiliaryMic = backupMic.checked
            }
            studio.recordBackupBus(selectedFile, backupAudio.currentIndex, backupProfile.currentIndex,
                                   backupRecordBuses.selectedBuses)
        }
    }
    component RecordingWriteCheck: ColumnLayout {
        id: writeCheck
        required property url folder
        required property var estimate
        readonly property var result: studio.recordingWriteCheck
        readonly property bool matchesFolder: result.folder !== undefined && result.folder.toString() === folder.toString()

        ActionButton {
            text: writeCheck.result.pending ? "Measuring write speed…" : "Measure write speed"
            enabled: writeCheck.estimate.bytesPerSecond !== undefined && !writeCheck.result.pending
            onClicked: studio.checkRecordingWrite(writeCheck.folder)
        }
        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: !writeCheck.matchesFolder || writeCheck.result.pending ? "" : writeCheck.result.error ||
                  "%1/s measured · %2/s estimated for these recordings"
                      .arg(writeCheck.result.rate).arg(writeCheck.estimate.writeRate)
            color: writeCheck.result.error || writeCheck.result.bytesPerSecond < writeCheck.estimate.bytesPerSecond
                   ? window.red : window.dim
            wrapMode: Text.WordWrap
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
                text: "%1 free · about %2 per hour with %3% reserve\nEstimated recording time %4 h %5 min"
                    .arg(recordingStorageDialog.storageInfo.available || "").arg(recordingStorageDialog.storageInfo.perHour || "")
                    .arg(recordingStorageDialog.storageInfo.marginPercent || "")
                    .arg(recordingStorageDialog.storageInfo.hours || "").arg(recordingStorageDialog.storageInfo.minutes || "")
                wrapMode: Text.Wrap
            }
            RecordingWriteCheck {
                Layout.fillWidth: true
                folder: recordingStorageDialog.folder
                estimate: recordingStorageDialog.storageInfo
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
                candidates.push({name: window.inputLabel(2), slot: 2})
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
                            text: modelData.height + "p · " + (modelData.audioTracks === 1 ? "1 audio track"
                                  : modelData.audioTracks > 1 ? modelData.audioTracks + " audio tracks" : "Video only")
                                  + " · " + modelData.path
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
                        isoFileDialog.additionalAudioBuses = isoRecordBuses.selectedBuses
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
            RecordingBusTracks {
                id: isoRecordBuses
                Layout.fillWidth: true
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
        property int additionalAudioBuses: 0
        title: "Save the isolated recording"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "mkv"
        nameFilters: ["Matroska video (*.mkv)"]
        onAccepted: studio.recordIsoTo(selectedFile, source, audio, profile, additionalAudioBuses)
    }
    ToolPanel {
        id: streamDialog
        objectName: "liveforgeStreamSettings"
        width: 580; height: 595
        title: "Streaming · RTMP / RTMPS"
        property int destinationIndex: 0
        property var drafts: []
        readonly property var route: studio.rtmpDestinations[destinationIndex]

        function selectDestination(index) {
            drafts[destinationIndex] = {
                server: destination.text, key: streamKey.text,
                bus: rtmpAudioBus.currentIndex, reconnect: autoReconnect.checked
            }
            const draft = drafts[index] || { server: "", key: "", bus: 0, reconnect: true }
            showStreamKey.checked = false
            destinationIndex = index
            destination.text = draft.server
            streamKey.text = draft.key
            rtmpAudioBus.currentIndex = draft.bus
            autoReconnect.checked = draft.reconnect
        }

        panelContent: ColumnLayout {
            spacing: 12
            RowLayout {
                Label { text: "Destination"; font.bold: true }
                ComboBox {
                    Layout.fillWidth: true
                    model: Array.from({length: studio.rtmpDestinationLimit}, (_, index) => "RTMP " + (index + 1))
                    Accessible.name: "RTMP destination"
                    onActivated: index => streamDialog.selectDestination(index)
                }
            }
            Label { text: "Server URL"; font.bold: true }
            TextField {
                id: destination; Layout.fillWidth: true
                enabled: !streamDialog.route.active
                placeholderText: "rtmps://server.example/live"
                Accessible.name: "Streaming server URL"
                selectByMouse: true
            }
            Label { text: "Stream key"; font.bold: true }
            RowLayout {
                TextField {
                    id: streamKey; Layout.fillWidth: true; enabled: !streamDialog.route.active
                    placeholderText: "Paste the key from your streaming service"
                    echoMode: showStreamKey.checked ? TextInput.Normal : TextInput.Password
                    Accessible.name: "Stream key"; selectByMouse: true
                }
                CheckBox { id: showStreamKey; text: "Show" }
            }
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: window.dim; text: "You can also paste a complete publish URL above and leave the key empty. The key is kept only for this session." }
            RowLayout {
                Label { text: "Audio bus" }
                ComboBox {
                    id: rtmpAudioBus
                    Layout.fillWidth: true
                    enabled: !streamDialog.route.active
                    model: studio.audioBusNames
                    Accessible.name: "RTMP audio bus"
                }
            }
            CheckBox { id: autoReconnect; text: "Reconnect automatically"; checked: true; enabled: !streamDialog.route.active }
            RowLayout {
                ActionButton {
                    text: streamDialog.route.active ? "Stop streaming" : "Start streaming"
                    accent: streamDialog.route.state === "Sending"
                    enabled: streamDialog.route.active || destination.text.trim().length > 0
                    onClicked: {
                        if (streamDialog.route.active)
                            studio.stopRtmpDestination(streamDialog.destinationIndex)
                        else
                            studio.startRtmpDestination(streamDialog.destinationIndex, destination.text, streamKey.text,
                                                        autoReconnect.checked, rtmpAudioBus.currentIndex)
                    }
                }
                BusyIndicator { running: streamDialog.route.state === "Starting" || streamDialog.route.state === "Reconnecting"; visible: running; Layout.preferredWidth: 28; Layout.preferredHeight: 28 }
                Label { text: streamDialog.route.state === "Sending" ? "Connected · Sending" : streamDialog.route.state === "Starting" ? "Connecting…" : streamDialog.route.state; color: streamDialog.route.state === "Sending" ? window.green : streamDialog.route.state === "Error" ? window.red : window.ink; font.bold: true }
            }
            Label { text: Math.round(streamDialog.route.kbps) + " kb/s · " + (streamDialog.route.bytes / 1048576).toFixed(1) + " MB sent · " + streamDialog.route.queuedVideoFrames + " video frames queued"; color: window.dim }
            Label { visible: streamDialog.route.retryCount > 0; text: "Reconnect attempt " + streamDialog.route.retryCount; color: window.dim }
            Label { Layout.fillWidth: true; visible: !!streamDialog.route.error; text: streamDialog.route.error; textFormat: Text.PlainText; wrapMode: Text.Wrap; color: window.red }
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: window.dim; text: "Connected means data is being sent to the server. Check the preview on your streaming service to confirm the public broadcast." }
        }
    }
    ToolPanel {
        id: internalRoutePanel
        objectName: "liveforgeInternalRoutes"
        width: 480; height: 350
        title: "Internal routes"
        property int routeIndex: 0
        property string pictureKey: "program"
        readonly property var route: studio.internalRoutes[routeIndex]
        readonly property var pictures: window.outputPictures.some(picture => picture.key === pictureKey)
            ? window.outputPictures : window.outputPictures.concat([{name: "Source unavailable", key: pictureKey}])
        function loadRoute(index: int) {
            routeIndex = index
            routeName.text = route.customName
            pictureKey = route.source
            routeAudio.currentIndex = route.audioBus
        }
        onVisibleChanged: if (visible) loadRoute(routeIndex)
        Connections {
            target: studio
            function onProjectOpening() { internalRoutePanel.close() }
        }
        panelContent: ColumnLayout {
            spacing: 12
            RowLayout {
                Label { text: "Route" }
                ComboBox {
                    Layout.fillWidth: true
                    model: studio.internalRoutes
                    textRole: "name"
                    currentIndex: internalRoutePanel.routeIndex
                    Accessible.name: "Internal route"
                    onActivated: index => internalRoutePanel.loadRoute(index)
                }
            }
            EditorField {
                id: routeName
                Layout.fillWidth: true
                maximumLength: 80
                placeholderText: "Route " + (internalRoutePanel.routeIndex + 1)
                enabled: !internalRoutePanel.route.publishing
                Accessible.name: "Route name"
            }
            RowLayout {
                Label { text: "Video source" }
                ComboBox {
                    id: routePicture
                    objectName: "liveforgeInternalRoutePicture"
                    Layout.fillWidth: true
                    model: internalRoutePanel.pictures
                    textRole: "name"
                    valueRole: "key"
                    currentIndex: model.findIndex(picture => picture.key === internalRoutePanel.pictureKey)
                    onActivated: internalRoutePanel.pictureKey = currentValue
                    enabled: !internalRoutePanel.route.publishing
                    Accessible.name: "Route video source"
                }
            }
            RowLayout {
                Label { text: "Audio bus" }
                ComboBox {
                    id: routeAudio
                    Layout.fillWidth: true
                    model: studio.audioBusNames
                    enabled: !internalRoutePanel.route.publishing
                    Accessible.name: "Route audio bus"
                }
            }
            RowLayout {
                ActionButton {
                    text: "Apply"
                    accent: true
                    enabled: !internalRoutePanel.route.publishing && routePicture.currentIndex >= 0 && routeAudio.currentIndex >= 0
                    onClicked: if (studio.configureInternalRoute(internalRoutePanel.routeIndex, routeName.text,
                                                                internalRoutePanel.pictureKey, routeAudio.currentIndex))
                        internalRoutePanel.loadRoute(internalRoutePanel.routeIndex)
                }
                Label {
                    visible: internalRoutePanel.route.publishing
                    text: "Publishing"
                    color: window.green
                }
            }
        }
    }
    ToolPanel {
        id: srtDialog
        objectName: "liveforgeSrtOutputs"
        width: 520; height: 462
        title: "SRT outputs"
        property int destinationIndex: 0
        property var drafts: []
        readonly property var route: studio.srtDestinations[destinationIndex]
        readonly property bool canConfigure: !route.active && route.state !== "Stopping" && !route.closing
        readonly property var videoSources: window.outputPictures.concat(studio.internalRoutes.filter(route => route.available))
        readonly property var selectedInternalRoute: studio.internalRoutes.find(route => route.key === srtVideoSource.currentValue)
        function selectDestination(index) {
            drafts[destinationIndex] = { mode: srtMode.currentIndex, bus: srtAudioBus.currentIndex,
                                        video: srtVideoSource.currentValue }
            destinationIndex = index
            const draft = drafts[index] || { mode: 0, bus: 0, video: "program" }
            srtMode.currentIndex = draft.mode
            srtAudioBus.currentIndex = draft.bus
            srtVideoSource.currentIndex = Math.max(0, videoSources.findIndex(source => source.key === draft.video))
            srtDestination.clear()
        }
        onVisibleChanged: if (!visible && srtDestination) srtDestination.clear()
        panelContent: ColumnLayout {
            spacing: 12
            RowLayout {
                Label { text: "Destination" }
                ComboBox {
                    Layout.fillWidth: true
                    model: Array.from({length: studio.srtDestinationLimit}, (_, index) => "SRT " + (index + 1))
                    Accessible.name: "SRT destination"
                    onActivated: index => srtDialog.selectDestination(index)
                }
            }
            TextField {
                id: srtDestination
                Layout.fillWidth: true
                enabled: srtDialog.canConfigure
                placeholderText: srtMode.currentValue === "listener" ? "srt://127.0.0.1:7001"
                    : srtMode.currentValue === "rendezvous" ? "srt://host:port?localport=7001" : "srt://host:port"
                echoMode: TextInput.Password
                Accessible.name: srtMode.currentValue === "listener" ? "SRT bind URL" : "SRT destination URL"
            }
            ComboBox {
                id: srtMode
                Layout.fillWidth: true
                enabled: srtDialog.canConfigure
                textRole: "label"
                valueRole: "mode"
                Accessible.name: "SRT connection mode"
                model: [
                    {label: "Caller", mode: "caller"},
                    {label: "Listener", mode: "listener"},
                    {label: "Rendezvous", mode: "rendezvous"}
                ]
            }
            RowLayout {
                Label { text: "Video source" }
                ComboBox {
                    id: srtVideoSource
                    Layout.fillWidth: true
                    enabled: srtDialog.canConfigure
                    model: srtDialog.videoSources
                    textRole: "name"
                    valueRole: "key"
                    Accessible.name: "SRT video source"
                }
            }
            RowLayout {
                Label { text: "Audio bus" }
                ComboBox {
                    id: srtAudioBus
                    Layout.fillWidth: true
                    visible: !srtDialog.selectedInternalRoute
                    enabled: srtDialog.canConfigure
                    model: studio.audioBusNames
                    Accessible.name: "SRT audio bus"
                }
                Label {
                    visible: !!srtDialog.selectedInternalRoute
                    text: srtDialog.selectedInternalRoute ? studio.audioBusNames[srtDialog.selectedInternalRoute.audioBus] : ""
                }
            }
            RowLayout {
                ActionButton {
                    text: srtDialog.route.active ? "Stop" : "Start"
                    accent: srtDialog.route.state === "Sending"
                    enabled: srtDialog.route.active || (srtDialog.canConfigure && srtVideoSource.currentIndex >= 0
                                                         && srtDestination.text.trim().length > 0)
                    onClicked: {
                        if (srtDialog.route.active) {
                            studio.stopSrtDestination(srtDialog.destinationIndex)
                        } else {
                            studio.startSrtDestination(srtDialog.destinationIndex, srtDestination.text,
                                                       srtMode.currentValue, srtAudioBus.currentIndex, srtVideoSource.currentValue)
                            if (srtDialog.route.active)
                                srtDestination.clear()
                        }
                    }
                }
                Label {
                    text: srtDialog.route.state
                    color: srtDialog.route.state === "Sending" ? window.green :
                           srtDialog.route.state === "Error" ? window.red : window.ink
                    font.bold: true
                }
            }
            Label {
                Layout.fillWidth: true
                visible: srtDialog.route.endpoint.length > 0
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                text: srtDialog.route.videoName + " · " + (srtDialog.route.sharedVideoEncoder ? "shared H.264 encoder" : "H.264 encoder")
                      + " · " + studio.audioBusNames[srtDialog.route.audioBus]
                      + " AAC · " + srtDialog.route.endpoint
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: window.dim
                visible: srtDialog.route.endpoint.length > 0
                text: Math.round(srtDialog.route.kbps) + " kb/s · " + (srtDialog.route.bytes / 1048576).toFixed(1)
                      + " MB sent · " + srtDialog.route.videoFrames + " video frames accepted"
                      + (srtDialog.route.mode === "listener" ? " · " + srtDialog.route.callers + " connected" : "")
            }
            Label {
                Layout.fillWidth: true
                visible: srtDialog.route.error.length > 0
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: window.red
                text: srtDialog.route.error
            }
        }
    }

    Dialog {
        id: productionCheck
        objectName: "liveforgeProductionCheck"
        anchors.centerIn: parent
        width: Math.min(660, window.width - 40)
        height: Math.min(525, window.height - 52)
        title: "Prepare production"
        standardButtons: Dialog.Close
        property var checks: []
        property var unavailableMedia: []
        property var storage: ({})
        property url folder
        function refresh() {
            checks = studio.runtimeChecks()
            unavailableMedia = studio.checkMediaFiles().filter(item => !item.ready)
            storage = folder.toString() ? studio.recordingStorage(folder, checkRecorders.value, checkProfile.currentIndex) : ({})
        }
        onOpened: refresh()

        contentItem: ScrollView {
            id: productionScroll
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                width: productionScroll.availableWidth
                spacing: 10
                Label {
                    Layout.fillWidth: true
                    text: "Project media"
                    font.weight: Font.DemiBold
                    color: window.ink
                }
                Label {
                    Layout.fillWidth: true
                    text: productionCheck.unavailableMedia.length ? "Unavailable files" : "No unavailable files reported"
                    color: productionCheck.unavailableMedia.length ? window.red : window.dim
                }
                Repeater {
                    model: productionCheck.unavailableMedia
                    delegate: Label {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.role + " · " + modelData.path
                        textFormat: Text.PlainText
                        wrapMode: Text.WrapAnywhere
                        color: window.dim
                        font.pixelSize: 12
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: "Recording storage"
                    font.weight: Font.DemiBold
                    color: window.ink
                }
                RowLayout {
                    Layout.fillWidth: true
                    ActionButton {
                        compact: true
                        text: "Choose folder…"
                        onClicked: productionFolder.open()
                    }
                    ComboBox {
                        id: checkProfile
                        objectName: "liveforgePreflightProfile"
                        Layout.fillWidth: true
                        model: studio.recordingProfiles
                        Accessible.name: "Recording profile"
                        onActivated: productionCheck.refresh()
                    }
                    SpinBox {
                        id: checkRecorders
                        from: 1
                        to: studio.recorderLimit
                        Accessible.name: "Number of simultaneous recordings"
                        onValueModified: productionCheck.refresh()
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: productionCheck.storage.error ||
                          (productionCheck.storage.available === undefined ? "Choose a recording folder to estimate capacity."
                           : "%1 free · %2 per hour with %3% reserve · %4 h %5 min".arg(productionCheck.storage.available)
                               .arg(productionCheck.storage.perHour).arg(productionCheck.storage.marginPercent)
                               .arg(productionCheck.storage.hours)
                               .arg(productionCheck.storage.minutes))
                    wrapMode: Text.WordWrap
                    color: productionCheck.storage.error ? window.red : window.dim
                }
                RecordingWriteCheck {
                    Layout.fillWidth: true
                    folder: productionCheck.folder
                    estimate: productionCheck.storage
                }
                Label {
                    Layout.fillWidth: true
                    text: "Software H.264 encoder capacity"
                    font.weight: Font.DemiBold
                    color: window.ink
                }
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: "Independent encoders" }
                    SpinBox {
                        id: checkEncoders
                        objectName: "liveforgePreflightEncoderCount"
                        from: 1
                        to: studio.encoderPreflightLimit
                        enabled: !studio.encoderPreflight.pending
                        Accessible.name: "Number of independent encoders to test"
                    }
                    ActionButton {
                        objectName: "liveforgeMeasureEncoders"
                        compact: true
                        text: studio.encoderPreflight.pending ? "Measuring…" : "Measure encoders"
                        enabled: !studio.encoderPreflight.pending && !studio.hasActiveMediaOutputs && checkProfile.currentIndex >= 0
                        onClicked: studio.checkEncoders(checkProfile.currentIndex, checkEncoders.value)
                    }
                }
                Label {
                    Layout.fillWidth: true
                    readonly property var result: studio.encoderPreflight
                    visible: studio.hasActiveMediaOutputs || (!result.pending &&
                        result.profile === checkProfile.currentIndex && result.encoders === checkEncoders.value)
                    text: studio.hasActiveMediaOutputs ? "Stop active outputs to measure encoder capacity."
                          : result.error || (result.finished
                            ? "%1 fps on the slowest encoder · %2 fps target · %3"
                                .arg(Number(result.slowestFps).toFixed(1)).arg(result.targetFps)
                                .arg(result.meetsTarget ? "Target met" : "Below target")
                            : "%1 fps on the slowest encoder when the sample timed out."
                                .arg(Number(result.slowestFps).toFixed(1)))
                    color: studio.hasActiveMediaOutputs ? window.dim : result.meetsTarget ? window.green : window.red
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                }
                Label {
                    Layout.fillWidth: true
                    text: "Media runtime"
                    font.weight: Font.DemiBold
                    color: window.ink
                }
                Repeater {
                    model: productionCheck.checks
                    delegate: Label {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.name + " · " + modelData.detail
                        textFormat: Text.PlainText
                        wrapMode: Text.WordWrap
                        color: !modelData.available && modelData.required ? window.red : window.dim
                    }
                }
                ActionButton { compact: true; text: "Refresh"; onClicked: productionCheck.refresh() }
            }
        }
    }
    FolderDialog {
        id: productionFolder
        title: "Choose recording folder"
        onAccepted: {
            productionCheck.folder = selectedFolder
            productionCheck.refresh()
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
        id: ptzDialog
        objectName: "liveforgeCameraPtz"
        anchors.centerIn: parent
        width: Math.min(560, window.width - 40)
        title: "Camera PTZ"
        standardButtons: Dialog.Close
        readonly property bool canMove: cameraPtz.configured && !cameraPtz.busy && !cameraPtz.moving && !cameraPtz.blocked
        function loadSettings() {
            const settings = cameraPtz.settings
            ptzProtocol.currentIndex = settings.visca ? 1 : 0
            ptzAddress.text = settings.visca ? settings.address : ""
            ptzPort.value = settings.port
            ptzEndpoint.text = settings.visca ? "" : settings.endpoint
            ptzProfile.text = settings.profile
            ptzOnvifAuth.currentIndex = settings.httpDigest ? 1 : 0
            ptzUser.text = settings.username
            ptzPassword.text = ""
            ptzInhibit.checked = settings.inhibit
        }
        onOpened: {
            if (!cameraPtz.sourceId && cameraPtz.sources.length) {
                const selected = cameraPtz.sources.find(source => source.slot === studio.preview)
                cameraPtz.selectSource((selected || cameraPtz.sources[0]).id)
            }
            loadSettings()
        }
        onClosed: {
            cameraPtz.cancelRecall()
            if (cameraPtz.moving)
                cameraPtz.stop()
            ptzPassword.text = ""
        }
        contentItem: ColumnLayout {
            spacing: 8
            ComboBox {
                id: ptzSource
                Layout.fillWidth: true
                model: cameraPtz.sources
                textRole: "name"
                valueRole: "id"
                currentIndex: indexOfValue(cameraPtz.sourceId)
                enabled: !cameraPtz.busy && !cameraPtz.moving
                Accessible.name: "Video input to control"
                onActivated: if (cameraPtz.selectSource(currentValue)) ptzDialog.loadSettings()
            }
            ComboBox {
                id: ptzProtocol
                Layout.fillWidth: true
                model: ["ONVIF", "VISCA over IP (Sony UDP)"]
                Accessible.name: "Camera control protocol"
                enabled: !cameraPtz.busy && !cameraPtz.moving
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                visible: ptzProtocol.currentIndex === 1
                Label { text: "Camera IPv4 address" }
                TextField {
                    id: ptzAddress
                    Layout.fillWidth: true
                    Accessible.name: "VISCA camera IPv4 address"
                }
                Label { text: "UDP port" }
                SpinBox {
                    id: ptzPort
                    from: 1
                    to: 65535
                    value: 52381
                    editable: true
                    Accessible.name: "VISCA UDP port"
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                visible: ptzProtocol.currentIndex === 0
                Label { text: "PTZ service URL" }
                TextField {
                    id: ptzEndpoint
                    Layout.fillWidth: true
                    placeholderText: "http://camera/onvif/ptz_service"
                    Accessible.name: "ONVIF PTZ service URL"
                }
                Label { text: "Profile token" }
                TextField { id: ptzProfile; Layout.fillWidth: true; Accessible.name: "ONVIF media profile token" }
                Label { text: "Authentication" }
                ComboBox {
                    id: ptzOnvifAuth
                    Layout.fillWidth: true
                    model: ["WS-Security UsernameToken", "HTTP Digest"]
                    Accessible.name: "ONVIF authentication"
                }
                Label { text: "Username" }
                TextField { id: ptzUser; Layout.fillWidth: true; Accessible.name: "Camera username" }
                Label { text: "Password" }
                TextField {
                    id: ptzPassword
                    Layout.fillWidth: true
                    echoMode: TextInput.Password
                    placeholderText: cameraPtz.settings.hasPassword ? "Saved for this session" : ""
                    Accessible.name: "Camera password"
                }
            }
            RowLayout {
                Layout.fillWidth: true
                CheckBox { id: ptzInhibit; text: "Block moves on Program"; checked: true }
                Item { Layout.fillWidth: true }
                ActionButton {
                    text: "Apply"
                    enabled: ptzSource.currentIndex >= 0 && !cameraPtz.busy && !cameraPtz.moving
                    onClicked: {
                        const applied = ptzProtocol.currentIndex === 1
                            ? cameraPtz.configureVisca(ptzAddress.text, ptzPort.value, ptzInhibit.checked)
                            : cameraPtz.configure(ptzEndpoint.text, ptzProfile.text, ptzUser.text, ptzPassword.text,
                                                  ptzInhibit.checked, ptzOnvifAuth.currentIndex === 1)
                        if (applied)
                            ptzPassword.text = ""
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Jog speed" }
                Slider {
                    id: ptzSpeed
                    Layout.fillWidth: true
                    from: 0.05
                    to: 1.0
                    stepSize: 0.05
                    value: 0.25
                    Accessible.name: "Camera jog speed"
                }
                Label { text: Math.round(ptzSpeed.value * 100) + "%" }
            }
            RowLayout {
                Layout.fillWidth: true
                Repeater {
                    model: [
                        { label: "Left", pan: -1, tilt: 0, zoom: 0 }, { label: "Right", pan: 1, tilt: 0, zoom: 0 },
                        { label: "Up", pan: 0, tilt: 1, zoom: 0 }, { label: "Down", pan: 0, tilt: -1, zoom: 0 },
                        { label: "Zoom +", pan: 0, tilt: 0, zoom: 1 }, { label: "Zoom −", pan: 0, tilt: 0, zoom: -1 }
                    ]
                    ActionButton {
                        required property var modelData
                        compact: true
                        text: modelData.label
                        enabled: ptzDialog.canMove
                        onClicked: cameraPtz.jog(modelData.pan * ptzSpeed.value, modelData.tilt * ptzSpeed.value,
                                                  modelData.zoom * ptzSpeed.value)
                    }
                }
                Item { Layout.fillWidth: true }
                ActionButton { compact: true; text: "Stop"; enabled: cameraPtz.configured && (!cameraPtz.settings.visca || cameraPtz.moving); onClicked: cameraPtz.stop() }
            }
            RowLayout {
                Layout.fillWidth: true
                ActionButton {
                    compact: true
                    text: "Read position"
                    enabled: cameraPtz.configured && !cameraPtz.busy
                    onClicked: cameraPtz.refreshPosition()
                }
                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: {
                        const p = cameraPtz.position
                        const digits = cameraPtz.settings.visca ? 0 : 2
                        const coords = [p.pan !== undefined ? "Pan " + p.pan.toFixed(digits) : "",
                                        p.tilt !== undefined ? "Tilt " + p.tilt.toFixed(digits) : "",
                                        p.zoom !== undefined ? "Zoom " + p.zoom.toFixed(digits) : ""]
                        const motion = [p.panTiltState || "", p.zoomState || ""].filter(value => value.length)
                        return coords.concat(motion).filter(value => value.length).join(" · ")
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: ptzPreset
                    Layout.fillWidth: true
                    model: cameraPtz.presets
                    textRole: "name"
                    valueRole: "id"
                    Accessible.name: "Camera preset"
                }
                ActionButton {
                    compact: true
                    text: "Read presets"
                    visible: !cameraPtz.settings.visca
                    enabled: cameraPtz.configured && !cameraPtz.busy
                    onClicked: cameraPtz.refreshPresets()
                }
                ActionButton {
                    compact: true
                    text: "Recall…"
                    enabled: ptzDialog.canMove && ptzPreset.currentIndex >= 0
                    onClicked: if (cameraPtz.prepareRecall(ptzPreset.currentValue)) ptzRecallDialog.open()
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: !cameraPtz.settings.visca
                TextField {
                    id: ptzPresetName
                    Layout.fillWidth: true
                    placeholderText: "New preset name"
                    Accessible.name: "New camera preset name"
                }
                ActionButton {
                    compact: true
                    text: "Store preset"
                    enabled: cameraPtz.configured && !cameraPtz.busy && !cameraPtz.moving && ptzPresetName.text.trim().length > 0
                    onClicked: if (cameraPtz.storePreset(ptzPresetName.text)) ptzPresetName.clear()
                }
            }
            ActionButton {
                compact: true
                text: "Store in selected slot"
                visible: cameraPtz.settings.visca
                enabled: cameraPtz.configured && !cameraPtz.busy && !cameraPtz.moving && ptzPreset.currentIndex >= 0
                onClicked: cameraPtz.storePreset(ptzPreset.currentValue)
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: cameraPtz.message || (cameraPtz.blocked ? "Moves blocked while this input is on Program."
                                                           : cameraPtz.moving ? "Camera move in progress." : "")
                visible: text.length > 0
                color: window.dim
            }
        }
    }
    Dialog {
        id: ptzRecallDialog
        anchors.centerIn: parent
        width: Math.min(380, window.width - 40)
        title: "Recall camera preset?"
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentItem: Label {
            wrapMode: Text.WordWrap
            text: "The camera will move to “" + cameraPtz.pendingPreset + "”."
        }
        onAccepted: cameraPtz.confirmRecall()
        onRejected: cameraPtz.cancelRecall()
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
                model: window.sceneInputs.slice(3, 5)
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
            for (let index = 0; index < studio.rtmpDestinationLimit; ++index)
                studio.stopRtmpDestination(index)
            for (let index = 0; index < studio.srtDestinations.length; ++index)
                studio.stopSrtDestination(index)
            studio.stopNdiOutput()
            studio.stopRecording()
            studio.stopBackupRecording()
            studio.stopIso()
            if (!window.programRecording && !window.backupRecording && !window.isoRecording)
                window.close()
        }
        Label { text: "LiveForge will stop streaming and finalize the recording."; wrapMode: Text.Wrap }
    }
}
