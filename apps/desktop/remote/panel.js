"use strict";

const byId = id => document.getElementById(id);
const status = byId("connection");
let token = "";
let state = null;
let timer = 0;
let busy = false;
let queued = null;
let midiAccess = null;
let learning = null;
const midiInputs = new Map();
const pressedBindings = new Set();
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
        midiAccess.removeEventListener("statechange", refreshMidiInputs);
    for (const input of midiInputs.values())
        input.removeEventListener("midimessage", receiveMidi);
    midiInputs.clear();
    pressedBindings.clear();
    midiAccess = null;
    learning = null;
    byId("midi-enable").textContent = "Enable MIDI";
    for (const id of ["midi-action", "midi-learn", "midi-bound", "midi-remove"])
        byId(id).disabled = true;
}

function disconnect(message) {
    clearTimeout(timer);
    token = "";
    state = null;
    queued = null;
    stopMidi();
    byId("desk").hidden = true;
    byId("login").hidden = false;
    byId("code").value = "";
    status.textContent = message;
}

async function request(action) {
    if (!token)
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
        state = await response.json();
        draw();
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
        else if (token)
            timer = setTimeout(() => request(), 500);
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
    byId("outputs").textContent = "Record A · " + state.record + "   RTMP · " + state.rtmp + "   SRT · " + state.srt;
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
    if (midiAccess)
        drawMidiActions();
}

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
    field.replaceChildren(...Object.entries(bindings).map(([key, binding]) => new Option(binding.label, key)));
    field.disabled = byId("midi-remove").disabled = !midiAccess || field.length === 0;
}

function persistMidi() {
    try {
        localStorage.setItem(midiStorage, JSON.stringify(bindings));
    } catch {
        midiStatus.textContent = "This browser could not save the bindings between sessions.";
    }
    drawMidiBindings();
}

function refreshMidiInputs() {
    for (const input of midiInputs.values())
        input.removeEventListener("midimessage", receiveMidi);
    midiInputs.clear();
    pressedBindings.clear();
    for (const [id, input] of midiAccess.inputs) {
        if (input.state === "connected") {
            input.addEventListener("midimessage", receiveMidi);
            midiInputs.set(id, input);
        }
    }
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
    if (!active) {
        pressedBindings.delete(key);
        return;
    }
    if (pressedBindings.has(key))
        return;
    pressedBindings.add(key);
    if (learning) {
        const label = (event.currentTarget.name || "MIDI") + " · Ch " + channel + " " + control + " " + number
            + " → " + learning.label;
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
        midiAccess.addEventListener("statechange", refreshMidiInputs);
        byId("midi-enable").textContent = "Disable MIDI";
        byId("midi-action").disabled = byId("midi-learn").disabled = false;
        drawMidiActions();
        drawMidiBindings();
        refreshMidiInputs();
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
