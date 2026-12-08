"use strict";

const byId = id => document.getElementById(id);
const status = byId("connection");
const drawing = byId("drawing");
const drawingContext = drawing.getContext("2d");
let stroke = null;
let token = "";
let state = null;
let timer = 0;
let busy = false;
let queued = null;
let eventSocket = null;
let eventsReady = false;
let retryEventsAt = 0;
let midiAccess = null;
let learning = null;
let midiControllerId = "";
let midiOutputId = "";
let midiOutput = null;
const midiInputs = new Map();
const pressedBindings = new Set();
const sentFeedback = new Map();
const feedbackEchoes = new Map();
const midiStatus = byId("midi-status");
const midiStorage = "liveforge-midi-v1";
let bindings = {};
try {
    const saved = JSON.parse(localStorage.getItem(midiStorage) || "{}");
    if (saved && typeof saved === "object" && !Array.isArray(saved))
        bindings = saved;
} catch {}

function stopMidi() {
    if (midiAccess)
        midiAccess.removeEventListener("statechange", refreshMidiPorts);
    for (const input of midiInputs.values())
        input.removeEventListener("midimessage", receiveMidi);
    midiInputs.clear();
    pressedBindings.clear();
    setMidiOutput(null);
    feedbackEchoes.clear();
    midiControllerId = midiOutputId = "";
    midiAccess = null;
    learning = null;
    byId("midi-enable").textContent = "Enable MIDI";
    for (const id of ["midi-action", "midi-learn", "midi-bound", "midi-remove",
                      "midi-controller", "midi-output", "midi-import", "midi-export"])
        byId(id).disabled = true;
}

function disconnect(message) {
    clearTimeout(timer);
    const socket = eventSocket;
    eventSocket = null;
    eventsReady = false;
    retryEventsAt = 0;
    socket?.close();
    token = "";
    state = null;
    queued = null;
    stopMidi();
    cancelDrawing();
    byId("desk").hidden = true;
    byId("login").hidden = false;
    byId("code").value = "";
    status.textContent = message;
}

function connectEvents() {
    if (typeof WebSocket !== "function" || eventSocket || performance.now() < retryEventsAt)
        return;
    const url = new URL("/v1/events", location.href);
    url.protocol = url.protocol === "https:" ? "wss:" : "ws:";
    const socket = new WebSocket(url);
    eventSocket = socket;
    socket.onopen = () => {
        if (socket === eventSocket)
            socket.send(token);
    };
    socket.onmessage = message => {
        if (socket !== eventSocket)
            return;
        let event;
        try { event = JSON.parse(message.data); } catch { return; }
        if (event?.version !== 1 || event.event !== "state" || event.state?.version !== 1)
            return;
        const connectionChanged = !eventsReady || event.state.locked !== state?.locked;
        eventsReady = true;
        state = event.state;
        draw();
        if (connectionChanged)
            status.textContent = state.locked ? "The local operator is using an editor." : "Connected";
    };
    socket.onclose = () => {
        if (socket !== eventSocket)
            return;
        const wasReady = eventsReady;
        eventSocket = null;
        eventsReady = false;
        retryEventsAt = performance.now() + 3000;
        if (wasReady)
            setTimeout(() => request(), 500);
    };
}

async function request(action) {
    if (!token || (!action && eventsReady))
        return;
    if (busy) {
        if (action && !queued)
            queued = { action, at: performance.now() };
        return;
    }
    busy = true;
    clearTimeout(timer);
    const code = token;
    try {
        const options = { headers: { Authorization: "Bearer " + code }, cache: "no-store" };
        if (action) {
            options.method = "POST";
            options.headers["Content-Type"] = "application/json";
            options.body = JSON.stringify(action);
        }
        const response = await fetch(action ? "/v1/action" : "/v1/state", options);
        if (token !== code)
            return;
        if (response.status === 401) {
            disconnect("The access code has expired or is incorrect.");
            return;
        }
        if (!response.ok && response.status !== 409)
            throw new Error("Remote desk unavailable");
        const snapshot = await response.json();
        if (token !== code)
            return;
        if (!eventsReady) {
            state = snapshot;
            draw();
            connectEvents();
        }
        status.textContent = response.status === 409 ? "Action unavailable at the desk."
            : state.locked ? "The local operator is using an editor." : "Connected";
    } catch {
        if (token === code)
            disconnect("The remote desk is unavailable.");
    } finally {
        busy = false;
        const next = queued;
        queued = null;
        if (token && next && performance.now() - next.at < 500)
            timer = setTimeout(() => request(next.action), 0);
        else if (token) {
            if (next?.action.action === "drawTelestrator")
                status.textContent = "The stroke expired before the desk was ready.";
            if (!eventsReady)
                timer = setTimeout(() => request(), 500);
        }
    }
}

function draw() {
    const inputName = slot => state.inputs.find(input => input.slot === slot)?.name ?? "Unavailable";
    byId("login").hidden = true;
    byId("desk").hidden = false;
    byId("preview").textContent = inputName(state.preview);
    byId("program").textContent = inputName(state.program);
    const canTake = !state.locked && !state.transitioning && !state.playlistRunning && state.program !== state.preview;
    byId("cut").disabled = byId("fade").disabled = !canTake;
    byId("blackout").disabled = state.locked;
    byId("blackout").textContent = state.blackedOut ? "Restore Program" : "Fade to black";
    byId("nextClip").disabled = state.locked || !state.playlistRunning;
    byId("scheduleHeld").disabled = state.locked || !state.scheduleArmed;
    byId("scheduleHeld").textContent = state.scheduleHeld ? "Resume schedule" : "Hold schedule";
    const canDraw = state.telestratorLive && !state.locked;
    drawing.setAttribute("aria-disabled", String(!canDraw));
    byId("drawing-clear").disabled = !canDraw;
    const drawingMessage = canDraw ? "Watch Program on your return feed. Release to send the stroke."
        : state.locked ? "The local operator has locked remote controls." : "The operator must take the drawing live.";
    const drawingStatus = byId("drawing-status");
    if (drawingStatus.textContent !== drawingMessage)
        drawingStatus.textContent = drawingMessage;
    if (!canDraw && stroke)
        cancelDrawing();
    byId("outputs").textContent = "Record A · " + state.record + "   RTMP · " + state.rtmp + "   SRT · " + state.srt
        + (state.ndi ? "   NDI · " + state.ndi : "");
    const sources = byId("sources");
    for (const input of state.inputs) {
        let button = Array.from(sources.children).find(item => item.dataset.source === input.id);
        if (!button) {
            button = document.createElement("button");
            button.dataset.source = input.id;
            button.onclick = () => request({ action: "preview", id: input.id });
            sources.append(button);
        }
        button.textContent = input.name;
        button.className = input.slot === state.program ? "program" : input.slot === state.preview ? "preview" : "";
        button.disabled = state.locked || state.transitioning;
    }
    for (const button of Array.from(sources.children)) {
        if (!state.inputs.some(input => input.id === button.dataset.source))
            button.remove();
    }
    if (midiAccess) {
        drawMidiActions();
        refreshMidiFeedback();
    }
}

function cancelDrawing() {
    stroke = null;
    drawingContext.clearRect(0, 0, drawing.width, drawing.height);
}

function addDrawingPoint(event) {
    const rect = drawing.getBoundingClientRect();
    const normalize = number => Math.round(Math.max(0, Math.min(1, number)) * 10000) / 10000;
    const point = [normalize((event.clientX - rect.left) / rect.width), normalize((event.clientY - rect.top) / rect.height)];
    const previous = stroke.points.at(-1) || point;
    if (stroke.points.length >= 64)
        stroke.points = stroke.points.filter((_, index) => index % 2 === 0 || index === stroke.points.length - 1);
    stroke.points.push(point);
    drawingContext.strokeStyle = stroke.erase ? "#bdc7be" : stroke.color;
    drawingContext.lineWidth = stroke.thickness / 2;
    drawingContext.lineCap = "round";
    drawingContext.beginPath();
    drawingContext.moveTo(previous[0] * drawing.width, previous[1] * drawing.height);
    drawingContext.lineTo(point[0] * drawing.width + 0.01, point[1] * drawing.height);
    drawingContext.stroke();
}

drawing.onpointerdown = event => {
    if (event.button !== 0 || stroke || drawing.getAttribute("aria-disabled") === "true")
        return;
    drawing.setPointerCapture(event.pointerId);
    stroke = { pointer: event.pointerId, points: [], thickness: Number(byId("drawing-width").value),
        color: byId("drawing-color").value, erase: byId("drawing-erase").checked };
    addDrawingPoint(event);
};
drawing.onpointermove = event => {
    if (stroke?.pointer === event.pointerId)
        addDrawingPoint(event);
};
drawing.onpointerup = event => {
    if (stroke?.pointer !== event.pointerId)
        return;
    addDrawingPoint(event);
    const { points, color, thickness, erase } = stroke;
    cancelDrawing();
    if (busy && queued) {
        status.textContent = "The desk is busy. Draw the stroke again.";
        return;
    }
    request({ action: "drawTelestrator", points, color, thickness, erase });
};
drawing.onlostpointercapture = event => {
    if (stroke?.pointer === event.pointerId)
        cancelDrawing();
};
byId("drawing-clear").onclick = () => request({ action: "clearTelestrator" });

function drawMidiActions() {
    const field = byId("midi-action");
    const current = field.value;
    const actions = [
        ["cut", "Cut"], ["fade", "Fade"], ["nextClip", "Next clip"],
        ...state.inputs.map(input => ["preview:" + input.id, "Preview · " + input.name])
    ];
    field.replaceChildren(...actions.map(([id, label]) => new Option(label, id)));
    if (actions.some(([id]) => id === current))
        field.value = current;
}

function drawMidiBindings() {
    const field = byId("midi-bound");
    field.replaceChildren(...Object.entries(bindings).filter(([, binding]) => binding?.label)
        .map(([key, binding]) => new Option(binding.label, key)));
    field.disabled = byId("midi-remove").disabled = !midiAccess || field.length === 0;
    const connected = midiInputs.has(midiControllerId);
    byId("midi-import").disabled = !connected;
    byId("midi-export").disabled = !connected || !controllerBindings().length;
}

function persistMidi() {
    try {
        localStorage.setItem(midiStorage, JSON.stringify(bindings));
    } catch {
        midiStatus.textContent = "This browser could not save the bindings between sessions.";
    }
    drawMidiBindings();
    refreshMidiFeedback();
}

function midiBindingParts(key) {
    try {
        const parts = JSON.parse(key);
        if (Array.isArray(parts) && parts.length === 4) {
            const [input, control, channel, number] = parts;
            if (typeof input === "string" && ["Note", "CC"].includes(control)
                && Number.isInteger(channel) && channel >= 1 && channel <= 16
                && Number.isInteger(number) && number >= 0 && number <= 127)
                return parts;
        }
    } catch {
        // Ignore obsolete or malformed browser storage entries.
    }
    return [];
}

function controllerBindings() {
    return Object.entries(bindings).filter(([key, value]) => typeof value?.action === "string" && typeof value.label === "string"
        && midiBindingParts(key)[0] === midiControllerId);
}

function midiLabel(controller, channel, control, number, target) {
    return ((controller || "MIDI") + " · Ch " + channel + " " + control + " " + number + " → " + target).slice(0, 256);
}

function sendMidiFeedback(key, value) {
    const [, kind, channel, number] = midiBindingParts(key);
    const statusByte = (kind === "CC" ? 0xb0 : 0x90) | (channel - 1);
    // Some controllers and virtual ports echo output on a different input port.
    const echoKey = JSON.stringify([kind, channel, number, value]);
    feedbackEchoes.set(echoKey, performance.now() + 40);
    try {
        midiOutput.send([statusByte, number, value]);
        return true;
    } catch {
        feedbackEchoes.delete(echoKey);
        return false;
    }
}

function setMidiOutput(port) {
    if (midiOutput === port)
        return;
    if (midiOutput?.state === "connected") {
        for (const [key, value] of sentFeedback)
            if (value)
                sendMidiFeedback(key, 0);
    }
    sentFeedback.clear();
    midiOutput = port;
}

function refreshMidiFeedback() {
    const now = performance.now();
    for (const [key, expires] of feedbackEchoes)
        if (expires <= now)
            feedbackEchoes.delete(key);
    if (!state || !midiOutput || midiOutput.state !== "connected")
        return;
    const lights = new Map();
    if (midiInputs.has(midiControllerId)) {
        for (const [key, binding] of controllerBindings()) {
            if (!binding.action.startsWith("preview:"))
                continue;
            const source = state.inputs.find(input => input.id === binding.action.slice(8));
            const tally = source ? state.videoTally?.[source.slot] : null;
            lights.set(key, tally?.program ? 127 : tally?.preview ? 64 : 0);
        }
    }
    for (const [key, value] of sentFeedback)
        if (!lights.has(key) && (!value || sendMidiFeedback(key, 0)))
            sentFeedback.delete(key);
    for (const [key, value] of lights)
        if (sentFeedback.get(key) !== value && sendMidiFeedback(key, value))
            sentFeedback.set(key, value);
}

function refreshMidiPorts() {
    // Keep held controls across changes to unrelated inputs and outputs.
    for (const [id, input] of midiInputs) {
        if (midiAccess.inputs.get(id) === input && input.state === "connected")
            continue;
        input.removeEventListener("midimessage", receiveMidi);
        midiInputs.delete(id);
        for (const key of pressedBindings)
            if (midiBindingParts(key)[0] === id)
                pressedBindings.delete(key);
    }
    for (const [id, input] of midiAccess.inputs) {
        if (input.state === "connected" && !midiInputs.has(id)) {
            input.addEventListener("midimessage", receiveMidi);
            midiInputs.set(id, input);
        }
    }
    const controller = byId("midi-controller");
    controller.replaceChildren(new Option("Select a controller", ""),
        ...Array.from(midiInputs, ([id, input]) => new Option(input.name || "MIDI input", id)));
    if (midiControllerId && !midiInputs.has(midiControllerId))
        controller.append(new Option("Selected controller is disconnected", midiControllerId));
    controller.value = midiControllerId;
    controller.disabled = !midiInputs.size;
    const outputs = [...midiAccess.outputs.values()].filter(output => output.state === "connected");
    const outputField = byId("midi-output");
    outputField.replaceChildren(new Option("Off", ""),
        ...outputs.map(output => new Option(output.name || "MIDI output", output.id)));
    const output = outputs.find(port => port.id === midiOutputId) ?? null;
    if (midiOutputId && !output)
        outputField.append(new Option("Selected output is disconnected", midiOutputId));
    outputField.value = midiOutputId;
    outputField.disabled = !outputs.length && !midiOutputId;
    setMidiOutput(output);
    drawMidiBindings();
    refreshMidiFeedback();
    midiStatus.textContent = midiInputs.size ? "MIDI inputs available: " + midiInputs.size : "Connect a MIDI controller.";
}

function receiveMidi(event) {
    const [statusByte, number, value] = event.data;
    const kind = statusByte & 0xf0;
    if (event.data.length < 3 || ![0x80, 0x90, 0xb0].includes(kind))
        return;
    const control = kind === 0xb0 ? "CC" : "Note";
    const channel = (statusByte & 0x0f) + 1;
    const key = JSON.stringify([event.currentTarget.id, control, channel, number]);
    const active = control === "CC" ? value >= 64 : kind === 0x90 && value > 0;
    const feedbackValue = kind === 0x80 ? 0 : value;
    if ((feedbackEchoes.get(JSON.stringify([control, channel, number, feedbackValue])) ?? 0) > performance.now())
        return;
    if (!active) {
        pressedBindings.delete(key);
        return;
    }
    if (pressedBindings.has(key))
        return;
    pressedBindings.add(key);
    if (learning) {
        const label = midiLabel(event.currentTarget.name, channel, control, number, learning.label);
        bindings[key] = { action: learning.action, label };
        learning = null;
        midiStatus.textContent = "Binding saved.";
        persistMidi();
        return;
    }
    const action = bindings[key]?.action;
    if (!state || state.locked || !action)
        return;
    if (action.startsWith("preview:")) {
        const id = action.slice(8);
        if (state.inputs.some(input => input.id === id))
            request({ action: "preview", id });
    } else {
        request({ action });
    }
}

byId("midi-enable").onclick = async () => {
    if (midiAccess) {
        stopMidi();
        midiStatus.textContent = "MIDI disconnected.";
        return;
    }
    if (!navigator.requestMIDIAccess) {
        midiStatus.textContent = "Web MIDI is unavailable in this browser or connection.";
        return;
    }
    const code = token;
    byId("midi-enable").disabled = true;
    try {
        const access = await navigator.requestMIDIAccess({ sysex: false });
        if (code !== token || !state)
            return;
        midiAccess = access;
        midiAccess.addEventListener("statechange", refreshMidiPorts);
        byId("midi-enable").textContent = "Disable MIDI";
        byId("midi-action").disabled = byId("midi-learn").disabled = false;
        drawMidiActions();
        refreshMidiPorts();
    } catch {
        midiStatus.textContent = "MIDI permission was not granted.";
    } finally {
        byId("midi-enable").disabled = false;
    }
};

byId("midi-learn").onclick = () => {
    const choice = byId("midi-action").selectedOptions[0];
    if (!choice)
        return;
    learning = { action: choice.value, label: choice.text };
    midiStatus.textContent = "Press a MIDI button or move a control past its midpoint.";
};
byId("midi-remove").onclick = () => {
    delete bindings[byId("midi-bound").value];
    persistMidi();
};

byId("midi-controller").onchange = event => {
    midiControllerId = event.currentTarget.value;
    drawMidiBindings();
    refreshMidiFeedback();
};

byId("midi-output").onchange = event => {
    midiOutputId = event.currentTarget.value;
    refreshMidiPorts();
};

byId("midi-export").onclick = () => {
    const profile = { version: 1, bindings: controllerBindings().map(([key, binding]) => {
        const [, control, channel, number] = midiBindingParts(key);
        const label = binding.label.match(/ → (.+)$/)?.[1] ?? binding.label;
        return { control, channel, number, action: binding.action, label };
    }) };
    const url = URL.createObjectURL(new Blob([JSON.stringify(profile, null, 2)], { type: "application/json" }));
    const link = document.createElement("a");
    link.href = url;
    link.download = "LiveForge-MIDI.json";
    document.body.append(link);
    link.click();
    link.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
};

const midiProfileFile = byId("midi-profile");
byId("midi-import").onclick = () => midiProfileFile.click();
midiProfileFile.onchange = async () => {
    const file = midiProfileFile.files[0];
    midiProfileFile.value = "";
    const controller = midiControllerId;
    const access = midiAccess;
    if (!file || !midiInputs.has(controller))
        return;
    try {
        if (file.size > 2 * 1024 * 1024)
            throw new Error("Profile is too large");
        const profile = JSON.parse(await file.text());
        if (profile.version !== 1 || !Array.isArray(profile.bindings) || profile.bindings.length > 4096)
            throw new Error("Invalid profile");
        const entries = {};
        for (const { control, channel, number, action, label } of profile.bindings) {
            if (!["Note", "CC"].includes(control) || !Number.isInteger(channel) || channel < 1 || channel > 16
                || !Number.isInteger(number) || number < 0 || number > 127
                || typeof action !== "string" || !/^(cut|fade|nextClip|preview:[^\r\n]{1,128})$/.test(action)
                || typeof label !== "string" || !label.length || label.length > 256)
                throw new Error("Invalid binding");
            const key = JSON.stringify([controller, control, channel, number]);
            if (Object.hasOwn(entries, key))
                throw new Error("Duplicate binding");
            entries[key] = { action, label: midiLabel(midiInputs.get(controller)?.name, channel, control, number, label) };
        }
        if (access !== midiAccess || controller !== midiControllerId || !midiInputs.has(controller))
            return;
        Object.assign(bindings, entries);
        midiStatus.textContent = "MIDI profile imported.";
        persistMidi();
    } catch {
        midiStatus.textContent = "The MIDI profile could not be read.";
    }
};

byId("login").onsubmit = event => {
    event.preventDefault();
    token = byId("code").value.trim();
    request();
};
byId("disconnect").onclick = () => disconnect("Disconnected.");
byId("cut").onclick = () => request({ action: "cut" });
byId("fade").onclick = () => request({ action: "fade" });
byId("nextClip").onclick = () => request({ action: "nextClip" });
byId("blackout").onclick = () => request({ action: "blackout", enabled: !state.blackedOut });
byId("scheduleHeld").onclick = () => request({ action: "scheduleHeld", enabled: !state.scheduleHeld });
