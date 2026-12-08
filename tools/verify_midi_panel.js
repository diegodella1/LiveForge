"use strict";

const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

class Field {
    constructor() {
        this.children = [];
        this.dataset = {};
        this.value = "";
    }
    get length() { return this.children.length; }
    replaceChildren(...nodes) {
        this.children = nodes;
        this.value = nodes[0]?.value ?? "";
    }
    append(...nodes) { this.children.push(...nodes); }
    getContext() { return { clearRect() {} }; }
    setAttribute() {}
    click() { this.onclick?.(); }
    remove() {}
}

class MidiPort extends EventTarget {
    constructor(id, name) {
        super();
        this.id = id;
        this.name = name;
        this.state = "connected";
        this.sent = [];
    }
    receive(bytes) {
        const event = new Event("midimessage");
        Object.defineProperty(event, "data", { value: Uint8Array.from(bytes) });
        this.dispatchEvent(event);
    }
    send(bytes) {
        this.sent.push(Array.from(bytes));
        this.echoTo?.receive(bytes);
    }
}

async function verify() {
    const remoteDirectory = path.join(__dirname, "../apps/desktop/remote");
    const html = fs.readFileSync(path.join(remoteDirectory, "index.html"), "utf8");
    const fields = new Map(Array.from(html.matchAll(/\bid="([^"]+)"/g), ([, id]) => [id, new Field()]));
    const byId = id => {
        assert.ok(fields.has(id), "Remote HTML has no field " + id);
        return fields.get(id);
    };
    const midi = new EventTarget();
    const controller = new MidiPort("input-a", "Controller A");
    const spare = new MidiPort("input-b", "Controller B");
    const output = new MidiPort("output-a", "Feedback A");
    const unrelated = new MidiPort("output-b", "Feedback B");
    midi.inputs = new Map([[controller.id, controller], [spare.id, spare]]);
    midi.outputs = new Map([[output.id, output]]);
    output.echoTo = controller;
    const key = (input, control, channel, number) => JSON.stringify([input.id, control, channel, number]);
    const sample = {
        preview: 4,
        program: 2,
        inputs: [{ id: "lake", slot: 2, name: "Lake" }, { id: "hill", slot: 4, name: "Hill" }],
        videoTally: { 2: { program: true }, 4: { preview: true } }
    };
    const requests = [];
    const store = new Map([["liveforge-midi-v1", JSON.stringify({
        [key(controller, "Note", 1, 60)]: { action: "preview:lake", label: "Controller A · Ch 1 Note 60 → Preview · Lake" },
        [key(controller, "Note", 1, 61)]: { action: "cut", label: "Controller A · Ch 1 Note 61 → Cut" },
        [key(controller, "CC", 2, 15)]: { action: "preview:hill", label: "Controller A · Ch 2 CC 15 → Preview · Hill" },
        [key(spare, "Note", 1, 23)]: { action: "fade", label: "Controller B · Ch 1 Note 23 → Fade" }
    })]]);
    let exportedFile;
    let now = 1000;
    const context = vm.createContext({
        document: { getElementById: byId, createElement: () => new Field(), body: new Field() },
        Option: class { constructor(text, value) { Object.assign(this, { text, value }); } },
        localStorage: { getItem: key => store.get(key), setItem: (key, value) => store.set(key, value) },
        navigator: { requestMIDIAccess: async () => midi },
        Blob,
        URL: { createObjectURL: blob => { exportedFile = blob; return "blob:test"; }, revokeObjectURL() {} },
        performance: { now: () => now },
        setTimeout: () => 1,
        clearTimeout() {},
        fetch: async (_path, options) => {
            if (options.body)
                requests.push(JSON.parse(options.body));
            return { ok: true, status: 200, json: async () => sample };
        },
        sample
    });
    const source = path.join(remoteDirectory, "panel.js");
    vm.runInContext(fs.readFileSync(source, "utf8"), context, { filename: source });
    vm.runInContext('token = "test"; state = sample', context);
    await byId("midi-enable").onclick();
    assert.equal(byId("midi-controller").value, "");
    byId("midi-controller").value = controller.id;
    byId("midi-controller").onchange({ currentTarget: byId("midi-controller") });
    assert.equal(output.sent.length, 0);
    byId("midi-output").value = output.id;
    byId("midi-output").onchange({ currentTarget: byId("midi-output") });
    assert.deepEqual(output.sent, [[0x90, 60, 127], [0xb1, 15, 64]]);
    assert.deepEqual(requests, []);
    vm.runInContext("draw()", context);
    assert.equal(output.sent.length, 2, "unchanged state must not repeat feedback");

    controller.receive([0x90, 61, 100]);
    await new Promise(setImmediate);
    midi.outputs.set(unrelated.id, unrelated);
    midi.dispatchEvent(new Event("statechange"));
    controller.receive([0x90, 61, 100]);
    assert.deepEqual(requests, [{ action: "cut" }], "port changes must not release a held control");
    controller.receive([0x80, 61, 0]);
    controller.receive([0x90, 61, 100]);
    await new Promise(setImmediate);
    assert.deepEqual(requests, [{ action: "cut" }, { action: "cut" }]);

    output.state = "disconnected";
    midi.dispatchEvent(new Event("statechange"));
    output.state = "connected";
    midi.dispatchEvent(new Event("statechange"));
    assert.deepEqual(output.sent.slice(-2), [[0x90, 60, 127], [0xb1, 15, 64]]);
    assert.deepEqual(unrelated.sent, []);
    assert.equal(requests.length, 2, "restoring feedback must not replay an action");
    sample.videoTally[2] = { preview: true };
    now += 500;
    vm.runInContext("draw()", context);
    assert.deepEqual(output.sent.at(-1), [0x90, 60, 64]);
    assert.equal(requests.length, 2, "echoed feedback must not trigger a Preview action");

    byId("midi-export").onclick();
    const profile = JSON.parse(await exportedFile.text());
    assert.equal(profile.version, 1);
    assert.equal(profile.bindings.length, 3);
    assert.ok(profile.bindings.every(binding => !JSON.stringify(binding).includes(controller.id)));
    assert.equal(profile.bindings[0].label, "Preview · Lake");

    byId("midi-controller").value = spare.id;
    byId("midi-controller").onchange({ currentTarget: byId("midi-controller") });
    const putProfile = async profile => {
        byId("midi-profile").files = [new Blob([JSON.stringify(profile)])];
        await byId("midi-profile").onchange();
    };
    await putProfile(profile);
    const saved = JSON.parse(store.get("liveforge-midi-v1"));
    assert.equal(saved[key(spare, "Note", 1, 60)].action, "preview:lake");
    assert.match(saved[key(spare, "Note", 1, 60)].label, /^Controller B/);
    assert.equal(saved[key(controller, "Note", 1, 60)].action, "preview:lake");
    assert.equal(saved[key(spare, "Note", 1, 23)].action, "fade");
    assert.deepEqual(output.sent.slice(-2), [[0x90, 60, 64], [0xb1, 15, 64]]);
    assert.equal(requests.length, 2, "a feedback echo on another input must not replay a binding");

    await putProfile({ version: 1, bindings: [...profile.bindings, { ...profile.bindings[0], action: "cut" }] });
    assert.equal(byId("midi-status").textContent, "The MIDI profile could not be read.");
    assert.deepEqual(JSON.parse(store.get("liveforge-midi-v1")), saved, "invalid import must not partially update bindings");
    byId("midi-enable").onclick();
    assert.deepEqual(output.sent.slice(-2), [[0x90, 60, 0], [0xb1, 15, 0]]);
    console.log("PASS MIDI debounce, feedback and reconnect, portable profiles, and atomic validation");
}

verify().catch(error => {
    console.error(error);
    process.exitCode = 1;
});
