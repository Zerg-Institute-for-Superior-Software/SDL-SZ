/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

// The test cases for the JavaScript in SDL's C files, see regress_emscripten_javascript.py.
// The script puts the code from the C files into BLOCKS and calls runCase().

let failures = 0;

function fail(message) {
    ++failures;
    console.log(`check failed: ${message}`);
}

function check(what, actual, expected) {
    actual = JSON.stringify(actual);
    expected = JSON.stringify(expected);
    if (actual !== expected) {
        fail(`${what} is ${actual}, expected ${expected}`);
    }
}

// Lets the promises that have been resolved call their handlers
function runPromises() {
    return new Promise((resolve) => setImmediate(resolve));
}

// The memory of the C code. Emscripten's own JavaScript functions always use numbers as addresses.
class Heap {
    memory = new ArrayBuffer(65536);
    bytes = new Uint8Array(this.memory).fill(0xAA);
    allocations = new Set();
    top = 1024;

    constructor(platform) {
        this.pointerSize = platform === 'wasm64' ? 8 : 4;
        // The memory before this address is missing here. So the addresses don't fit into 32 bits on wasm64,
        // and not into a signed integer on wasm32.
        this.base = platform === 'wasm64' ? 0x120000000 : 0x90000000;
        this.HEAP32 = new Proxy(new Int32Array(this.memory), {
            get: (words, i) => {
                if (i === 'subarray') {
                    return (begin, end) => words.subarray(begin - this.base / 4, end - this.base / 4);
                }
                return words[i - this.base / 4];
            },
            set: (words, i, value) => { words[i - this.base / 4] = value; return true; },
        });
    }

    readPointer(address) {
        const view = new DataView(this.memory, address - this.base);
        return this.pointerSize === 8 ? Number(view.getBigUint64(0, true)) : view.getUint32(0, true);
    }

    writePointer(address, value) {
        const view = new DataView(this.memory, address - this.base);
        this.pointerSize === 8 ? view.setBigUint64(0, BigInt(value), true) : view.setUint32(0, value, true);
    }

    malloc(size) {
        const address = this.base + this.top;
        this.top += (size + 16) & ~15;
        this.allocations.add(address);
        return address;
    }

    free(address) {
        if (address !== 0 && !this.allocations.delete(address)) {
            fail(`${address} is freed, but not allocated`);
        }
    }

    newString(text) {
        const encoded = new TextEncoder().encode(`${text}\0`);
        const address = this.malloc(encoded.length);
        this.bytes.set(encoded, address - this.base);
        return address;
    }

    readString(address) {
        const start = address - this.base;
        return new TextDecoder().decode(this.bytes.slice(start, this.bytes.indexOf(0, start)));
    }
}

// A web page with SDL. "globals" has everything that the JavaScript in the C files can see.
class Page {
    constructor(platform, globals) {
        this.platform = platform;
        this.heap = new Heap(platform);
        this.globals = {
            Module: {},
            HEAP32: this.heap.HEAP32,
            UTF8ToString: (address) => this.heap.readString(address),
            stringToNewUTF8: (text) => this.heap.newString(text),
            _Emscripten_force_free: this.compiled('p', (address) => this.heap.free(address)),
            _SDL_free: this.compiled('p', (address) => this.heap.free(address)),
            _SDL_malloc: this.compiled('p', (size) => this.pointer(this.heap.malloc(size))),
            ...globals,
        };
        this.run('SDL_InitSubSystem', {});
        this.SDL3 = this.globals.Module.SDL3;
    }

    // A pointer or a size_t the way that compiled C functions take and return it
    pointer(address) {
        return this.platform === 'wasm64' ? BigInt(address) : address | 0;
    }

    // A compiled C function. "types" has a letter for each parameter: p for pointers and size_t, i for int.
    compiled(types, callback) {
        return (...args) => callback(...args.map((arg, i) => {
            const expected = types[i] === 'p' ? typeof this.pointer(0) : 'number';
            if (typeof arg !== expected) {
                throw new TypeError(`Parameter ${i} is a ${typeof arg}, but it has to be a ${expected}`);
            }
            return types[i] === 'p' && this.platform === 'wasm32' ? arg >>> 0 : Number(arg);
        }));
    }

    // Emscripten's dynCall(). "functions" has the compiled functions by address. The first letter of "types" is for
    // the result, and only pointers are converted.
    dynCall(functions, types, address, args) {
        if (!(address in functions)) {
            throw new Error(`There is no function at ${address}`);
        }
        return functions[address](...args.map((arg, i) => (types[i + 1] === 'p' ? this.pointer(arg) : arg)));
    }

    // The blocks of JavaScript in a C function
    blocks(name) {
        const blocks = BLOCKS[this.platform].filter((block) => block.function === name);
        if (blocks.length === 0) {
            throw new Error(`${name} has no JavaScript`);
        }
        return blocks;
    }

    // Runs a block of JavaScript. "values" has the values of the C expressions that are passed to it.
    // Emscripten passes pointers as numbers, but a size_t is a BigInt on wasm64.
    runBlock(block, values) {
        const args = {};
        block.arguments.forEach((expression, i) => {
            if (!(expression in values)) {
                throw new Error(`The value of "${expression}" is missing`);
            }
            args[`$${i}`] = values[expression];
        });
        const scope = { ...this.globals, ...args };
        return new Function(...Object.keys(scope), block.code)(...Object.values(scope));
    }

    // Runs all JavaScript of a C function
    run(name, values) {
        this.blocks(name).forEach((block) => this.runBlock(block, values));
    }
}

//
// Audio
//

class FakeTrack {
    readyState = 'live';
    stop() { this.readyState = 'ended'; }
}

class FakeStream {
    track = new FakeTrack();
    tracks = [this.track];
    getTracks() { return [...this.tracks]; }
    getAudioTracks() { return [...this.tracks]; }
    removeTrack(track) { this.tracks = this.tracks.filter((t) => t !== track); }
}

class FakeAudioNode {
    connect() {}
    disconnect() {}
}

class FakeAudioContext {
    state = 'running';
    sampleRate = 48000;
    destination = new FakeAudioNode();
    createMediaStreamSource() { return new FakeAudioNode(); }
    createScriptProcessor() { return new FakeAudioNode(); }
    createBuffer(channels, length) { return { getChannelData: () => new Float32Array(length) }; }
    resume() {}
    close() { this.state = 'closed'; }
}

class AudioPage extends Page {
    // What the C code does for each buffer
    iterate = () => {};

    constructor() {
        const prompts = [];
        const timers = new Set();
        super('wasm32', {
            AudioContext: FakeAudioContext,
            autoResumeAudioContext() {},
            clearInterval: (id) => timers.delete(id),
            dynCall: () => this.iterate(),
            navigator: {
                mediaDevices: { getUserMedia: () => new Promise((resolve) => prompts.push(resolve)) },
                userActivation: { hasBeenActive: true },
            },
            setInterval: (callback) => { timers.add(callback); return callback; },
        });
        this.prompts = prompts;
        this.timers = timers;
    }

    open(recording) {
        const values = {
            'device': 1000,
            'device->recording': recording ? 1 : 0,
            'device->sample_frames': 2048,
            'device->spec.channels': 1,
            'SDL_PlaybackAudioThreadIterate': 100,
            'SDL_RecordingAudioThreadIterate': 200,
        };
        // If a block is only about the other kind of device, the C code doesn't run it
        const [used, unused] = recording ? ['audio_recording', 'audio_playback'] : ['audio_playback', 'audio_recording'];
        this.blocks('EMSCRIPTENAUDIO_OpenDevice')
            .filter((block) => block.code.includes(used) || !block.code.includes(unused))
            .forEach((block) => this.runBlock(block, values));
    }

    close(recording) {
        this.run('EMSCRIPTENAUDIO_CloseDevice', { 'device->recording': recording ? 1 : 0 });
    }

    // The user answers the oldest question for permission
    async allowMicrophone() {
        const stream = new FakeStream();
        this.prompts.shift()(stream);
        await runPromises();
        return stream;
    }
}

async function closeAudioContext() {
    const page = new AudioPage();

    for (const recording of [false, true]) {
        page.open(recording);
        const context = page.SDL3.audioContext;
        check('context of an open device', context.state, 'running');
        page.close(recording);
        check('context after closing the only device', context.state, 'closed');
    }

    for (const recording of [false, true]) {
        page.open(true);
        const context = page.SDL3.audioContext;
        page.open(false);
        check('both devices use the same context', page.SDL3.audioContext === context, true);
        page.close(recording);
        check('context of the other device', context.state, 'running');
        page.open(recording);
        check('context after opening the device again', page.SDL3.audioContext === context, true);
        page.close(!recording);
        check('context of the other device', context.state, 'running');
        page.close(recording);
        check('context after closing both devices', context.state, 'closed');
    }
}

// The callback of the app can close the device, so it is gone when dynCall() returns
async function closeInCallback() {
    for (const recording of [false, true]) {
        for (const silent of [false, true]) {
            const page = new AudioPage();
            const buffer = new FakeAudioContext().createBuffer(1, 2048);
            const what = `${silent ? 'silent ' : ''}${recording ? 'recording' : 'playback'}`;
            let calls = 0;

            if (silent) {
                page.globals.AudioContext = class extends FakeAudioContext { state = 'suspended'; };
            }
            page.open(recording);
            if (recording && !silent) {
                await page.allowMicrophone();
            }
            const context = page.SDL3.audioContext;
            const device = recording ? page.SDL3.audio_recording : page.SDL3.audio_playback;
            page.iterate = () => {
                ++calls;
                page.close(recording);
            };
            try {
                if (silent) {
                    [...page.timers].forEach((callback) => callback());
                } else {
                    device.scriptProcessorNode.onaudioprocess({ inputBuffer: buffer, outputBuffer: buffer });
                }
            } catch (e) {
                fail(`closing during ${what} throws ${e}`);
            }
            check(`number of callbacks during ${what}`, calls, 1);
            check(`number of timers after ${what}`, page.timers.size, 0);
            check(`context after ${what}`, context.state, 'closed');
        }
    }
}

async function closeMicrophone() {
    const page = new AudioPage();

    page.open(true);
    check('number of timers', page.timers.size, 1);
    const stream = await page.allowMicrophone();
    check('number of timers', page.timers.size, 0);
    check('microphone while the device is open', stream.track.readyState, 'live');
    page.close(true);
    check('microphone after closing the device', stream.track.readyState, 'ended');
}

async function microphoneAllowedAfterClose() {
    const page = new AudioPage();

    page.open(true);
    page.close(true);
    check('number of timers', page.timers.size, 0);
    let stream = await page.allowMicrophone();
    check('microphone after closing the device', stream.track.readyState, 'ended');

    // The answer to the first question must not affect the device that has been opened since then
    page.open(true);
    page.close(true);
    page.open(false);
    page.open(true);
    stream = await page.allowMicrophone();
    check('microphone of the closed device', stream.track.readyState, 'ended');
    check('number of timers', page.timers.size, 1);
    stream = await page.allowMicrophone();
    check('microphone of the open device', stream.track.readyState, 'live');
    check('number of timers', page.timers.size, 0);
    page.close(true);
    check('microphone after closing the device', stream.track.readyState, 'ended');
    page.close(false);

    // Only playback is open when the user answers
    page.open(true);
    page.close(true);
    page.open(false);
    stream = await page.allowMicrophone();
    check('microphone during playback', stream.track.readyState, 'ended');
    page.close(false);
}

async function dummyAudioWasm64() {
    for (const platform of ['wasm32', 'wasm64']) {
        const timers = [];
        const calls = [];
        const iterate = (name) => page.compiled('p', (device) => calls.push(`${name} ${device - page.heap.base}`));
        const page = new Page(platform, {
            clearInterval: (id) => { timers[id] = undefined; },
            dynCall: (...args) => page.dynCall({ 100: iterate('playback'), 200: iterate('recording') }, ...args),
            setInterval: (callback, ms) => timers.push({ callback, ms }) - 1,
        });
        const runTimers = () => {
            timers.filter((timer) => timer).forEach((timer) => timer.callback());
            return calls.splice(0);
        };
        const open = (recording, address) => page.run('DUMMYAUDIO_OpenDevice', {
            'device': page.heap.base + address,
            'device->recording ? 1 : 0': recording ? 1 : 0,
            'device->recording ? SDL_RecordingAudioThreadIterate : SDL_PlaybackAudioThreadIterate': recording ? 200 : 100,
            'device->sample_frames': 1024,
            'device->spec.freq': 8000,
        });
        const close = (recording) => page.run('DUMMYAUDIO_CloseDevice', { 'device->recording ? 1 : 0': recording ? 1 : 0 });

        page.run('DUMMYAUDIO_Init', {});
        open(false, 16);
        check(`${platform}: calls during playback`, runTimers(), ['playback 16']);
        open(true, 32);
        check(`${platform}: calls with both devices`, runTimers(), ['playback 16', 'recording 32']);
        check(`${platform}: milliseconds between the calls`, timers.map((timer) => timer.ms), [128, 128]);
        close(false);
        check(`${platform}: calls during recording`, runTimers(), ['recording 32']);
        close(true);
        check(`${platform}: calls without a device`, runTimers(), []);
    }
}

//
// Drag and drop
//

class FakeCanvas {
    listeners = [];

    addEventListener(type, callback) {
        this.listeners.push({ type, callback });
    }

    removeEventListener(type, callback) {
        this.listeners = this.listeners.filter((l) => l.type !== type || l.callback !== callback);
    }

    getBoundingClientRect() {
        return { left: 10, top: 20 };
    }

    dispatch(type, event) {
        this.listeners.filter((l) => l.type === type).forEach((l) => {
            try {
                l.callback({ type, preventDefault() {}, clientX: 13, clientY: 24, ...event });
            } catch (e) {
                fail(`the ${type} handler throws ${e}`);
            }
        });
    }
}

// The used part of Emscripten's file system, with the errors of the real one
class FakeFS {
    entries = new Map([['/tmp', 0o040777]]);

    find(path) {
        const names = [];
        path.split('/').filter((name) => name !== '' && name !== '.').forEach((name) => {
            name === '..' ? names.pop() : names.push(name);
        });
        return `/${names.join('/')}`;
    }

    names(path) {
        const prefix = `${this.find(path)}/`;
        return [...this.entries.keys()].filter((p) => p.startsWith(prefix)).map((p) => p.slice(prefix.length));
    }

    lstat(path) {
        const mode = this.entries.get(this.find(path));
        if (mode === undefined) {
            throw new Error(`ENOENT ${path}`);
        }
        return { mode };
    }

    stat(path) { return this.lstat(path); }
    isDir(mode) { return (mode & 0o170000) === 0o040000; }
    isFile(mode) { return (mode & 0o170000) === 0o100000; }

    create(path, mode) {
        this.lstat(`${path}/..`);
        this.entries.set(this.find(path), mode);
    }

    mkdir(path) {
        if (this.entries.has(this.find(path))) {
            throw new Error(`EEXIST ${path}`);
        }
        this.create(path, 0o040777);
    }

    readdir(path) {
        this.lstat(path);
        return ['.', '..', ...this.names(path).filter((name) => !name.includes('/'))];
    }

    rmdir(path) {
        if (!this.isDir(this.lstat(path).mode)) {
            throw new Error(`ENOTDIR ${path}`);
        } else if (this.names(path).length > 0) {
            throw new Error(`ENOTEMPTY ${path}`);
        }
        this.entries.delete(this.find(path));
    }

    unlink(path) {
        if (this.isDir(this.lstat(path).mode)) {
            throw new Error(`EPERM ${path}`);
        }
        this.entries.delete(this.find(path));
    }

    open(path) { this.create(path, 0o100666); }
    write() {}
    close() {}
}

class DropPage extends Page {
    canvas = new FakeCanvas();
    events = [];
    readers = [];

    constructor(platform) {
        super(platform, { FS: new FakeFS() });
        const page = this;
        const send = (types, describe) => this.compiled(types, (window, ...args) => {
            if (window !== this.window) {
                fail(`an event is sent to ${window}, but the window is ${this.window}`);
            }
            this.events.push(describe(...args));
        });
        Object.assign(this.globals, {
            document: { querySelector: (selector) => (selector === '#canvas' ? this.canvas : null) },
            FileReader: class {
                readAsArrayBuffer(file) { page.readers.push({ reader: this, file }); }
            },
            _Emscripten_SendDragCompleteEvent: send('p', () => 'complete'),
            _Emscripten_SendDragEvent: send('pp', (event) => `position ${this.heap.HEAP32[event / 4]} ${this.heap.HEAP32[event / 4 + 1]}`),
            _Emscripten_SendDragFileEvent: send('pp', (name) => `file ${this.heap.readString(name)}`),
            _Emscripten_SendDragTextEvent: send('pp', (text) => `text ${this.heap.readString(text)}`),
        });
        this.canvasId = this.heap.newString('#canvas');
    }

    createWindow() {
        this.window = this.heap.malloc(100);
        this.run('Emscripten_set_drag_event_callbacks', {
            'data': this.window,
            'data->canvas_id': this.canvasId,
            'sizeof (Emscripten_DropEvent)': this.pointer(8),
        });
    }

    destroyWindow() {
        try {
            this.run('Emscripten_unset_drag_event_callbacks', { 'data->canvas_id': this.canvasId });
        } catch (e) {
            fail(`destroying the window throws ${e}`);
        }
        this.heap.free(this.window);
        this.window = 0;
    }

    // The browser knows the names of the dropped files, but their content has to be read
    dropFiles(...names) {
        const files = names.map((name) => ({ name }));
        files.item = (i) => files[i];
        this.canvas.dispatch('drop', { dataTransfer: { types: ['Files'], files } });
    }

    dropText(text) {
        this.canvas.dispatch('drop', { dataTransfer: { types: ['text/plain'], files: [], getData: () => text } });
    }

    finishReading() {
        this.readers.splice(0).forEach(({ reader, file }) => {
            try {
                if (file.name === 'unreadable') {
                    reader.onerror({ target: reader });
                } else {
                    reader.result = new ArrayBuffer(5);
                    reader.onload({ target: reader });
                }
            } catch (e) {
                fail(`the handler for ${file.name} throws ${e}`);
            }
        });
    }

    takeEvents() {
        return this.events.splice(0);
    }
}

async function dropCompleteAfterFiles() {
    const page = new DropPage('wasm32');

    page.createWindow();
    const allocations = page.heap.allocations.size;
    page.canvas.dispatch('dragover');
    page.dropFiles('a.txt', 'b.txt');
    check('events before the files are read', page.takeEvents(), ['position 3 4']);
    page.finishReading();
    check('events of two files', page.takeEvents(), ['file /tmp/filedrop/0/a.txt', 'file /tmp/filedrop/1/b.txt', 'complete']);

    page.dropFiles('unreadable', 'c.txt', 'unreadable');
    page.finishReading();
    check('events with unreadable files', page.takeEvents(), ['file /tmp/filedrop/2/c.txt', 'complete']);

    // Nothing has to be read, so the drop is complete right away
    page.dropFiles();
    check('events of an empty drop', page.takeEvents(), ['complete']);
    page.dropText('hello');
    check('events of a text', page.takeEvents(), ['text hello', 'complete']);
    page.canvas.dispatch('drop', { dataTransfer: { types: ['text/html'], files: [] } });
    check('events of an unsupported type', page.takeEvents(), ['complete']);
    page.canvas.dispatch('dragleave');
    check('events of leaving the canvas', page.takeEvents(), ['complete']);
    check('number of allocations', page.heap.allocations.size, allocations);
}

async function destroyWindowAfterFileDrop() {
    const page = new DropPage('wasm32');
    const fs = page.globals.FS;
    const destroy = (what) => {
        page.destroyWindow();
        check(`listeners after ${what}`, page.canvas.listeners.map((l) => l.type), []);
        check(`files after ${what}`, fs.names('/tmp'), ['other.txt']);
    };

    fs.open('/tmp/other.txt');
    page.createWindow();
    destroy('no drop');

    page.createWindow();
    page.dropFiles('a.txt', 'b.txt');
    page.finishReading();
    check('files after the drop', fs.names('/tmp/filedrop'), ['0', '0/a.txt', '1', '1/b.txt']);
    destroy('a drop');

    page.takeEvents();
    page.createWindow();
    page.dropFiles('a.txt');
    page.finishReading();
    check('events of the next window', page.takeEvents(), ['file /tmp/filedrop/0/a.txt', 'complete']);

    // The app can do what it likes with the files
    fs.unlink('/tmp/filedrop/0/a.txt');
    fs.mkdir('/tmp/filedrop/0/sub');
    fs.open('/tmp/filedrop/0/sub/new.txt');
    destroy('changes by the app');

    page.createWindow();
    fs.rmdir('/tmp/filedrop');
    destroy('removal by the app');
}

async function destroyWindowDuringFileDrop() {
    const page = new DropPage('wasm32');

    page.createWindow();
    page.dropFiles('a.txt', 'unreadable');
    page.dropFiles('unreadable');
    page.destroyWindow();
    page.finishReading();
    check('events without a window', page.takeEvents(), []);
    check('files without a window', page.globals.FS.names('/tmp'), []);

    // The files were not dropped on the window that uses the canvas now
    page.createWindow();
    page.dropFiles('a.txt', 'b.txt');
    page.destroyWindow();
    page.createWindow();
    page.finishReading();
    check('events of the next window', page.takeEvents(), []);
    page.dropFiles('c.txt');
    page.finishReading();
    check('events of the next window', page.takeEvents(), ['file /tmp/filedrop/0/c.txt', 'complete']);
    page.destroyWindow();
    check('allocated strings', page.heap.allocations.size, 1);
}

async function dropWasm64() {
    for (const platform of ['wasm32', 'wasm64']) {
        const page = new DropPage(platform);

        page.createWindow();
        const allocations = page.heap.allocations.size;
        page.canvas.dispatch('dragover');
        check(`${platform}: events of moving over the canvas`, page.takeEvents(), ['position 3 4']);
        page.canvas.dispatch('dragleave');
        check(`${platform}: events of leaving the canvas`, page.takeEvents(), ['complete']);
        page.dropText('hello');
        check(`${platform}: events of a text`, page.takeEvents(), ['text hello', 'complete']);
        page.dropFiles('a.txt', 'b.txt');
        page.finishReading();
        check(`${platform}: events of two files`, page.takeEvents(), ['file /tmp/filedrop/0/a.txt', 'file /tmp/filedrop/1/b.txt', 'complete']);
        check(`${platform}: number of allocations`, page.heap.allocations.size, allocations);
        page.destroyWindow();
    }
}

//
// File dialogs
//

class DialogPage extends Page {
    results = [];

    constructor(platform) {
        super(platform, { FS: new FakeFS() });
        const result = (types, describe) => this.compiled(types, (callback, userdata, ...args) => {
            check('callback and userdata', [callback, userdata], [100, this.userdata]);
            this.results.push(describe(...args));
        });
        Object.assign(this.globals, {
            document: { createElement: () => (this.input = { click() {} }) },
            _malloc: (size) => (this.outOfMemory ? 0 : this.heap.malloc(size)),
            _SDL_Emscripten_OnFileDialogCancel: result('ppi', () => 'cancel'),
            _SDL_Emscripten_OnFileDialogComplete: result('pppi', (list) => this.readList(list)),
            _SDL_Emscripten_OnFileDialogError: result('ppi', () => 'error'),
        });
        this.userdata = this.heap.malloc(4);
    }

    readList(list) {
        const names = [];
        for (let address = list; this.heap.readPointer(address) !== 0; address += this.heap.pointerSize) {
            const name = this.heap.readPointer(address);
            if (!this.heap.allocations.has(name)) {
                return `the list has the wild pointer ${name} after ${names}`;
            }
            names.push(this.heap.readString(name));
        }
        return names;
    }

    // Each filter has a name and a pattern
    open(filters) {
        const size = this.heap.pointerSize;
        const array = this.heap.malloc(filters.length * 2 * size);
        filters.flat().forEach((text, i) => {
            this.heap.writePointer(array + i * size, text === null ? 0 : this.heap.newString(text));
        });
        this.run('SDL_SYS_ShowFileDialogWithProperties', {
            'callback': 100,
            'userdata': this.userdata,
            'filters': array,
            'nfilters': filters.length,
            'allow_many': 1,
            'sizeof (void *)': this.pointer(size),
            '(int)sizeof (void *)': size,
        });
    }

    async choose(...names) {
        this.input.files = names.map((name) => ({ name, arrayBuffer: async () => new ArrayBuffer(5) }));
        this.input.onchange();
        await runPromises();
        return this.results.splice(0);
    }
}

async function dialogWasm64() {
    for (const platform of ['wasm32', 'wasm64']) {
        const page = new DialogPage(platform);

        page.open([['Images', 'png;jpg'], ['Texts', 'txt'], [null, '*']]);
        check(`${platform}: accepted files`, page.input.accept, '.png, .jpg, .txt');
        let allocations = page.heap.allocations.size;
        check(`${platform}: one file`, await page.choose('a.png'), [['/tmp/filedialog/0/a.png']]);
        check(`${platform}: allocations after one file`, page.heap.allocations.size, allocations);

        page.open([]);
        check(`${platform}: accepted files without a filter`, page.input.accept, '');
        allocations = page.heap.allocations.size;
        check(`${platform}: three files`, await page.choose('b', 'c', 'd'),
            [['/tmp/filedialog/1/b', '/tmp/filedialog/2/c', '/tmp/filedialog/3/d']]);
        check(`${platform}: allocations after three files`, page.heap.allocations.size, allocations);

        page.open([]);
        check(`${platform}: no file`, await page.choose(), ['cancel']);
        page.open([]);
        page.input.oncancel();
        check(`${platform}: dialog canceled`, page.results.splice(0), ['cancel']);
        page.open([]);
        page.outOfMemory = true;
        check(`${platform}: out of memory`, await page.choose('e'), ['error']);
    }
}

//
// Custom cursors
//

async function cursorWasm64() {
    for (const platform of ['wasm32', 'wasm64']) {
        const image = [];
        const address = (pointer) => (platform === 'wasm64' ? Number(pointer) : pointer >>> 0);
        const page = new Page(platform, {
            document: {
                createElement: () => ({
                    getContext: () => ({
                        createImageData: (w, h) => ({ data: new Uint8ClampedArray(w * h * 4) }),
                        putImageData: ({ data }) => image.push(...data),
                    }),
                    toDataURL: () => 'data:image/png;base64,1234',
                }),
            },
            stringToUTF8: (text, pointer, size) => {
                if (typeof pointer !== 'number') {
                    throw new TypeError(`The address is a ${typeof pointer}`);
                }
                const encoded = new TextEncoder().encode(`${text}\0`);
                check(`${platform}: size of the URL`, size, encoded.length);
                page.heap.bytes.set(encoded, address(pointer) - page.heap.base);
            },
        });
        const pixels = page.heap.malloc(2 * 1 * 4);
        page.heap.HEAP32[pixels / 4] = 0x04030201;
        page.heap.HEAP32[pixels / 4 + 1] = 0x08070605;

        for (const [x, y, position] of [[0, 0, ')'], [1, 0, ') 1 0']]) {
            const [block] = page.blocks('Emscripten_CreateCursor');
            const url = page.runBlock(block, { 'surface->w': 2, 'surface->h': 1, 'hot_x': x, 'hot_y': y, 'conv_surf->pixels': pixels });
            check(`${platform}: cursor`, page.heap.readString(address(url)), `url(data:image/png;base64,1234${position}, auto`);
            check(`${platform}: pixels`, image.splice(0), [1, 2, 3, 4, 5, 6, 7, 8]);
            page.heap.free(address(url));
        }
        check(`${platform}: number of allocations`, page.heap.allocations.size, 1);
    }
}

//
// The start of the app, before SDL_Init()
//

class StartPage extends Page {
    environment = {};
    calls = [];

    constructor(platform, search) {
        super(platform, { FS: new FakeFS() });
        const setenv = this.compiled('ppi', (name, value, overwrite) => {
            check('overwrite', overwrite, 1);
            this.environment[this.heap.readString(name)] = this.heap.readString(value);
        });
        Object.assign(this.globals, {
            Module: {},
            IDBFS: {},
            window: { location: { search } },
            dynCall: (...args) => this.dynCall({ 500: setenv }, ...args),
            _CallSDLEmscriptenMainFunction: this.compiled('ipp', (...args) => this.calls.push(args)),
        });
        Object.assign(this.globals.FS, {
            mkdirTree: (path) => this.globals.FS.entries.set(path, 0o040777),
            mount: (type, options, path) => this.globals.FS.lstat(path),
            syncfs: (populate, callback) => { this.finishSync = callback; },
        });
        const path = this.heap.newString('/saves');
        this.argv = this.heap.malloc(16);
        this.run('SDL_RunApp', {
            '"/saves"': path,
            'argc': 1,
            'argv': this.argv,
            'mainFunction': 600,
            'SDL_setenv_unsafe': 500,
            '(int)sizeof (void *)': this.heap.pointerSize,
        });
        this.heap.free(path);
    }
}

async function startWasm64() {
    for (const platform of ['wasm32', 'wasm64']) {
        const page = new StartPage(platform, '?SDL_APP_NAME=My%20app&level=3&SDL_RENDER_DRIVER=software');
        check(`${platform}: environment`, page.environment, { SDL_APP_NAME: 'My app', SDL_RENDER_DRIVER: 'software' });
        check(`${platform}: number of allocations`, page.heap.allocations.size, 1);
        check(`${platform}: calls before the files are there`, page.calls, []);
        page.finishSync(null);
        check(`${platform}: calls after the files are there`, page.calls, [[1, page.argv, 600]]);
    }
}

//
// Clipboard
//

class ClipboardPage extends Page {
    written = [];
    listeners = new Map();
    intervals = new Map();
    nextIntervalId = 1;
    clearedIntervals = [];

    constructor(platform, { hasNavigatorClipboard = true, onclipboardchange = false, readHandler = null } = {}) {
        super(platform, {});
        const page = this;
        const heapU8Proxy = {
            slice: (begin, end) => {
                if (typeof begin !== 'number' || typeof end !== 'number') {
                    throw new TypeError(`HEAPU8.slice requires number offsets, got ${typeof begin}, ${typeof end}`);
                }
                return page.heap.bytes.slice(begin - page.heap.base, end - page.heap.base);
            },
            set: (src, offset) => {
                if (typeof offset !== 'number') {
                    throw new TypeError(`HEAPU8.set requires number offset, got ${typeof offset}`);
                }
                page.heap.bytes.set(src, offset - page.heap.base);
            },
        };
        const clipboardObj = hasNavigatorClipboard ? {
            read: () => (readHandler ? readHandler() : Promise.resolve([])),
            write: (items) => {
                page.written.push(items);
                return Promise.resolve();
            },
            addEventListener: (ev, fn) => page.listeners.set(ev, fn),
            removeEventListener: (ev, fn) => {
                if (page.listeners.get(ev) === fn) {
                    page.listeners.delete(ev);
                }
            },
        } : undefined;
        if (clipboardObj && onclipboardchange) {
            clipboardObj.onclipboardchange = null;
        }
        class FakeBlob {
            constructor(parts, opts) {
                this.parts = parts;
                this.type = opts ? opts.type : '';
            }
            async arrayBuffer() {
                const u8 = this.parts[0];
                return u8.buffer.slice(u8.byteOffset, u8.byteOffset + u8.byteLength);
            }
        }
        class FakeClipboardItem {
            constructor(items) {
                if (Object.keys(items).length === 0) {
                    throw new TypeError('ClipboardItem cannot be empty');
                }
                this.items = items;
            }
        }
        this.globals.Module.HEAPU8 = heapU8Proxy;
        Object.assign(this.globals, {
            HEAPU8: heapU8Proxy,
            navigator: hasNavigatorClipboard ? { clipboard: clipboardObj } : {},
            Blob: FakeBlob,
            ClipboardItem: FakeClipboardItem,
            setInterval: (fn, ms) => {
                const id = page.nextIntervalId++;
                page.intervals.set(id, { fn, ms });
                return id;
            },
            clearInterval: (id) => {
                page.clearedIntervals.push(id);
                page.intervals.delete(id);
            },
            lengthBytesUTF8: (text) => new TextEncoder().encode(text).length,
            stringToUTF8: (text, pointer, maxBytes) => {
                if (typeof pointer !== 'number') {
                    throw new TypeError(`stringToUTF8 pointer must be number, got ${typeof pointer}`);
                }
                const encoded = new TextEncoder().encode(`${text}\0`);
                const n = Math.min(encoded.length, maxBytes);
                page.heap.bytes.set(encoded.subarray(0, n), pointer - page.heap.base);
            },
        });
    }

    init() {
        this.run('Emscripten_InitClipboard', {});
    }

    quit() {
        this.run('Emscripten_QuitClipboard', {});
    }

    has(mime) {
        const p = this.heap.newString(mime);
        const [block] = this.blocks('Emscripten_HasClipboardData');
        const res = this.runBlock(block, { mime_type: p });
        this.heap.free(p);
        return res;
    }

    setData(entries, commitModeOverride = null) {
        const blocks = this.blocks('Emscripten_SetClipboardData');
        this.runBlock(blocks[0], {});
        for (const [mime, payload] of entries) {
            const pMime = this.heap.newString(mime);
            const encoded = new TextEncoder().encode(payload);
            const pData = this.heap.malloc(encoded.length);
            this.heap.bytes.set(encoded, pData - this.heap.base);
            this.runBlock(blocks[1], {
                mime_type: pMime,
                clipboard_data: this.pointer(pData),
                '(int)clipboard_data_size': encoded.length,
            });
            this.heap.free(pData);
            this.heap.free(pMime);
        }
        const mode = (commitModeOverride !== null) ? commitModeOverride : (entries.length > 0 ? 1 : 0);
        this.runBlock(blocks[2], { commit_mode: mode });
    }

    getData(mime) {
        const blocks = this.blocks('Emscripten_GetClipboardData');
        const pMime = this.heap.newString(mime);
        const len = this.runBlock(blocks[0], { mime_type: pMime });
        if (len < 0) {
            this.heap.free(pMime);
            return null;
        }
        const outPtr = this.heap.malloc(len + 1);
        const ok = this.runBlock(blocks[1], {
            mime_type: pMime,
            retval: this.pointer(outPtr),
            '(int)buflen': len,
        });
        const bytes = ok ? this.heap.bytes.slice(outPtr - this.heap.base, outPtr - this.heap.base + len) : null;
        this.heap.free(outPtr);
        this.heap.free(pMime);
        return bytes ? new TextDecoder().decode(bytes) : null;
    }

    pumpDirtyMimes() {
        const blocks = this.blocks('Emscripten_PumpClipboardEvents');
        const count = this.runBlock(blocks[0], {});
        if (count <= 0) {
            if (count === 0) {
                this.runBlock(blocks[1], {});
            }
            return count < 0 ? null : [];
        }
        const result = [];
        for (let i = 0; i < count; ++i) {
            const byteLen = this.runBlock(blocks[3], { i });
            const buf = this.heap.malloc(byteLen + 1);
            this.runBlock(blocks[4], { i, buf: this.pointer(buf), 'byte_len + 1': byteLen + 1 });
            result.push(this.heap.readString(buf));
            this.heap.free(buf);
        }
        this.runBlock(blocks[5], {});
        return result;
    }
}

async function clipboardWasm64() {
    for (const platform of ['wasm32', 'wasm64']) {
        // 1. Non-HTTPS / missing navigator.clipboard must never throw.
        const insecure = new ClipboardPage(platform, { hasNavigatorClipboard: false });
        insecure.init();
        check(`${platform}: insecure has text/plain`, insecure.has('text/plain'), 0);
        check(`${platform}: insecure prototype pollution toString`, insecure.has('toString'), 0);
        check(`${platform}: insecure prototype pollution __proto__`, insecure.has('__proto__'), 0);
        check(`${platform}: insecure prototype pollution constructor`, insecure.has('constructor'), 0);
        insecure.setData([['text/plain', 'local-only']]);
        check(`${platform}: insecure roundtrip`, insecure.getData('text/plain'), 'local-only');
        insecure.setData([]); // Clear must not construct empty ClipboardItem
        check(`${platform}: insecure cleared`, insecure.has('text/plain'), 0);
        insecure.quit();

        // 2. Secure context with wasm32 + wasm64 BigInt pointers.
        const page = new ClipboardPage(platform, { hasNavigatorClipboard: true, onclipboardchange: true });
        page.init();
        page.setData([
            ['text/plain', 'hello wasm64'],
            ['text/html', '<b>hello</b>'],
        ]);
        check(`${platform}: write called once`, page.written.length, 1);
        check(`${platform}: get text/plain`, page.getData('text/plain'), 'hello wasm64');
        check(`${platform}: get text/html`, page.getData('text/html'), '<b>hello</b>');
        check(`${platform}: missing mime`, page.getData('image/png'), null);
        check(`${platform}: dirty stayed 0 on own set`, page.pumpDirtyMimes(), null);

        // 3. Overflow/OOM rollback (commit_mode = -1) must clear pending_contents and staged contents without writing.
        page.setData([['text/plain', 'partial-before-oom']], -1);
        check(`${platform}: rollback did not write`, page.written.length, 1);
        check(`${platform}: rollback cleared pending_contents`, page.SDL3.clipboard.pending_contents, null);
        check(`${platform}: rollback cleared staged contents`, page.has('text/plain'), 0);

        page.quit();
        check(`${platform}: clipboardchange listener removed`, page.listeners.size, 0);
    }
}

async function clipboardAsyncRaces() {
    let pendingResolvers = [];
    const defer = () => {
        let resolve;
        const promise = new Promise((r) => { resolve = r; });
        pendingResolvers.push(resolve);
        return { promise, resolve };
    };

    let readCall = 0;
    const textBlob1 = defer();
    const htmlBlob1 = defer();
    const staleBlob = defer();

    const makeItem = (map) => ({
        types: Object.keys(map),
        getType: (t) => map[t],
    });

    const page = new ClipboardPage('wasm64', {
        hasNavigatorClipboard: true,
        onclipboardchange: false,
        readHandler: () => {
            ++readCall;
            if (readCall === 1) {
                return Promise.resolve([makeItem({
                    'text/plain': textBlob1.promise,
                    'text/html': htmlBlob1.promise,
                })]);
            }
            if (readCall === 2) {
                // Identical contents: must NOT set dirty again.
                return Promise.resolve([makeItem({
                    'text/plain': Promise.resolve({ arrayBuffer: async () => new TextEncoder().encode('alpha').buffer }),
                    'text/html': Promise.resolve({ arrayBuffer: async () => new TextEncoder().encode('<i>beta</i>').buffer }),
                })]);
            }
            // Stale slow read that will resolve AFTER SetClipboardData().
            return Promise.resolve([makeItem({
                'text/plain': staleBlob.promise,
            })]);
        },
    });

    page.init();
    // First has() triggers prepare() + read #1 + setInterval fallback.
    check('initial empty while read #1 pending', page.has('text/plain'), 0);
    check('polling interval registered', page.intervals.size, 1);

    // Resolve text/html BEFORE text/plain (out of order!) to verify per-MIME closure capture.
    htmlBlob1.resolve({ arrayBuffer: async () => new TextEncoder().encode('<i>beta</i>').buffer });
    await runPromises();
    // Atomic swap: neither should appear until ALL blobs finish.
    check('atomic swap waits for all MIME blobs', page.has('text/html'), 0);

    textBlob1.resolve({ arrayBuffer: async () => new TextEncoder().encode('alpha').buffer });
    await runPromises();
    await runPromises();

    check('out-of-order text/plain intact', page.getData('text/plain'), 'alpha');
    check('out-of-order text/html intact', page.getData('text/html'), '<i>beta</i>');
    const mimes = page.pumpDirtyMimes();
    check('external change fired dirty mimes', mimes.sort(), ['text/html', 'text/plain']);

    // Read #2 returns identical bytes -> must keep contents AND NOT re-fire dirty.
    page.globals.Module.SDL3.clipboard.refresh();
    await runPromises();
    await runPromises();
    check('identical poll stays clean', page.pumpDirtyMimes(), null);
    check('contents preserved during poll', page.getData('text/plain'), 'alpha');

    // Start slow Read #3, then overwrite via SetClipboardData() BEFORE Read #3 finishes.
    page.globals.Module.SDL3.clipboard.refresh();
    await runPromises();
    page.setData([['text/plain', 'fresh-from-app']]);
    staleBlob.resolve({ arrayBuffer: async () => new TextEncoder().encode('STALE-OVERWRITE').buffer });
    await runPromises();
    await runPromises();
    check('stale async read did NOT clobber SetClipboardData', page.getData('text/plain'), 'fresh-from-app');
    check('stale async read did NOT mark dirty', page.pumpDirtyMimes(), null);

    page.quit();
    check('polling interval cleared on quit', page.intervals.size, 0);
    check('clearInterval called once', page.clearedIntervals.length, 1);
}

//
// WebHID HIDAPI
//

class FakeWebHIDDevice {
    constructor(opts) {
        this.vendorId = opts.vendorId;
        this.productId = opts.productId;
        this.productName = opts.productName;
        this.collections = opts.collections;
        this.opened = !!opts.opened;
        this.listeners = new Map();
        this.sentReports = [];
        this.sentFeatureReports = [];
        this.featureResponses = opts.featureResponses || {};
        this.closeCount = 0;
        this.openCount = 0;
    }

    addEventListener(type, fn) {
        if (!this.listeners.has(type)) {
            this.listeners.set(type, new Set());
        }
        this.listeners.get(type).add(fn);
    }

    removeEventListener(type, fn) {
        if (this.listeners.has(type)) {
            this.listeners.get(type).delete(fn);
        }
    }

    listenerCount(type) {
        return this.listeners.has(type) ? this.listeners.get(type).size : 0;
    }

    emitInputReport(reportId, bytes) {
        const arr = new Uint8Array(bytes);
        const view = new DataView(arr.buffer);
        const set = this.listeners.get('inputreport');
        if (set) {
            for (const fn of [...set]) {
                fn({ device: this, reportId, data: view });
            }
        }
    }

    async open() {
        this.openCount++;
        this.opened = true;
    }

    async close() {
        this.closeCount++;
        this.opened = false;
    }

    async sendReport(reportId, data) {
        this.sentReports.push({ reportId, data: Array.from(data) });
    }

    async sendFeatureReport(reportId, data) {
        this.sentFeatureReports.push({ reportId, data: Array.from(data) });
    }

    async receiveFeatureReport(reportId) {
        const bytes = this.featureResponses[reportId] || [reportId, 0x11, 0x22, 0x33, 0x44];
        const arr = new Uint8Array(bytes);
        return new DataView(arr.buffer);
    }
}

class WebHIDPage extends Page {
    constructor(platform, initialDevices, withHid = true) {
        const hidListeners = new Map();
        const hidDevices = initialDevices ? [...initialDevices] : [];
        const nav = withHid ? {
            hid: {
                getDevices: async () => [...hidDevices],
                addEventListener(type, fn) {
                    if (!hidListeners.has(type)) {
                        hidListeners.set(type, new Set());
                    }
                    hidListeners.get(type).add(fn);
                },
                removeEventListener(type, fn) {
                    if (hidListeners.has(type)) {
                        hidListeners.get(type).delete(fn);
                    }
                },
            },
        } : {};
        super(platform, { navigator: nav });
        this.hidListeners = hidListeners;
        this.hidDevices = hidDevices;
        this.globals.HEAPU8 = new Proxy(this.heap.bytes, {
            get: (bytes, prop) => {
                if (typeof prop === 'string' && /^\d+$/.test(prop)) {
                    return bytes[Number(prop) - this.heap.base];
                }
                return bytes[prop];
            },
            set: (bytes, prop, val) => {
                bytes[Number(prop) - this.heap.base] = val;
                return true;
            },
        });
        this.globals.stringToUTF32 = (str, outPtr, maxBytes) => {
            const view = new DataView(this.heap.memory, outPtr - this.heap.base, maxBytes);
            let offset = 0;
            for (const ch of str) {
                if (offset + 8 > maxBytes) {
                    break;
                }
                view.setUint32(offset, ch.codePointAt(0), true);
                offset += 4;
            }
            if (offset + 4 <= maxBytes) {
                view.setUint32(offset, 0, true);
            }
        };
    }

    readUTF32(ptr, maxChars) {
        const view = new DataView(this.heap.memory, ptr - this.heap.base, maxChars * 4);
        let out = '';
        for (let i = 0; i < maxChars; ++i) {
            const cp = view.getUint32(i * 4, true);
            if (cp === 0) {
                break;
            }
            out += String.fromCodePoint(cp);
        }
        return out;
    }

    emitHidEvent(type, device) {
        const set = this.hidListeners.get(type);
        if (set) {
            for (const fn of [...set]) {
                fn({ device });
            }
        }
    }

    hidInit() {
        return this.runBlock(this.blocks('hid_init')[0], {});
    }

    hidExit() {
        return this.runBlock(this.blocks('hid_exit')[0], {});
    }

    hidEnumerateCount() {
        return this.runBlock(this.blocks('hid_enumerate')[0], {});
    }

    hidEnumerateIdAt(idx) {
        return this.runBlock(this.blocks('hid_enumerate')[1], { idx });
    }

    createDeviceInfo(deviceId) {
        const blocks = this.blocks('create_device_info_for_device');
        const exists = this.runBlock(blocks[0], { device_id: deviceId });
        if (!exists) {
            return null;
        }
        const vendorId = this.runBlock(blocks[1], { device_id: deviceId });
        const productId = this.runBlock(blocks[2], { device_id: deviceId });
        const strPtr = this.heap.malloc(512);
        this.runBlock(blocks[3], {
            device_id: deviceId,
            product_string: strPtr,
            '(int)sizeof(product_string)': 512,
        });
        const productName = this.readUTF32(strPtr, 128);
        this.heap.free(strPtr);
        const usagePage = this.runBlock(blocks[4], { device_id: deviceId });
        const usage = this.runBlock(blocks[5], { device_id: deviceId });
        const inputReports = this.runBlock(blocks[6], { device_id: deviceId });
        return { vendorId, productId, productName, usagePage, usage, inputReports };
    }

    openPath(deviceId) {
        return this.runBlock(this.blocks('hid_open_path')[0], { device_id: deviceId });
    }

    writeReport(deviceId, reportId, payloadBytes) {
        const ptr = this.heap.malloc(Math.max(1, payloadBytes.length));
        payloadBytes.forEach((b, i) => { this.heap.bytes[ptr - this.heap.base + i] = b; });
        const res = this.runBlock(this.blocks('hid_write')[0], {
            'dev->device_id': deviceId,
            '(int)data[0]': reportId,
            'data + 1': ptr,
            'length - 1': this.pointer(payloadBytes.length),
        });
        this.heap.free(ptr);
        return res;
    }

    readReport(deviceId, maxLen) {
        const guardLen = maxLen + 4;
        const ptr = this.heap.malloc(guardLen);
        this.heap.bytes.fill(0xCC, ptr - this.heap.base, ptr - this.heap.base + guardLen);
        const res = this.runBlock(this.blocks('hid_read_timeout')[0], {
            'dev->device_id': deviceId,
            data: ptr,
            length: this.pointer(maxLen),
        });
        const out = res > 0 ? Array.from(this.heap.bytes.slice(ptr - this.heap.base, ptr - this.heap.base + res)) : [];
        // Sentinel bytes beyond maxLen must stay untouched
        for (let i = maxLen; i < guardLen; ++i) {
            check(`read guard byte ${i}`, this.heap.bytes[ptr - this.heap.base + i], 0xCC);
        }
        this.heap.free(ptr);
        return { res, out };
    }

    sendFeature(deviceId, reportId, payloadBytes) {
        const ptr = this.heap.malloc(Math.max(1, payloadBytes.length));
        payloadBytes.forEach((b, i) => { this.heap.bytes[ptr - this.heap.base + i] = b; });
        const res = this.runBlock(this.blocks('hid_send_feature_report')[0], {
            'dev->device_id': deviceId,
            '(int)data[0]': reportId,
            'data + 1': ptr,
            'length - 1': this.pointer(payloadBytes.length),
        });
        this.heap.free(ptr);
        return res;
    }

    getFeature(deviceId, reportId, maxLen) {
        const guardLen = maxLen + 4;
        const ptr = this.heap.malloc(guardLen);
        this.heap.bytes.fill(0xDD, ptr - this.heap.base, ptr - this.heap.base + guardLen);
        const res = this.runBlock(this.blocks('hid_get_feature_report')[0], {
            'dev->device_id': deviceId,
            report_id: reportId,
            data: ptr,
            length: this.pointer(maxLen),
        });
        const out = res > 0 ? Array.from(this.heap.bytes.slice(ptr - this.heap.base, ptr - this.heap.base + res)) : [];
        for (let i = maxLen; i < guardLen; ++i) {
            check(`feature guard byte ${i}`, this.heap.bytes[ptr - this.heap.base + i], 0xDD);
        }
        this.heap.free(ptr);
        return { res, out };
    }

    closePath(deviceId) {
        this.runBlock(this.blocks('hid_close')[0], { 'dev->device_id': deviceId });
    }
}

async function webhidWasm64() {
    for (const platform of ['wasm32', 'wasm64']) {
        const pad = new FakeWebHIDDevice({
            vendorId: 0x054C,
            productId: 0x0CE6,
            productName: 'DualSense Test',
            collections: [{ usagePage: 0x01, usage: 0x05, inputReports: [1, 2, 3] }],
            featureResponses: { 0x05: [0x05, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE] },
        });
        const emptyColPad = new FakeWebHIDDevice({
            vendorId: 0x057E,
            productId: 0x2009,
            productName: 'EmptyCollections',
            collections: [],
        });

        const page = new WebHIDPage(platform, [pad, emptyColPad]);
        check(`${platform}: hidInit supported`, page.hidInit(), 1);
        await runPromises();

        check(`${platform}: enumerate count`, page.hidEnumerateCount(), 2);
        const id1 = page.hidEnumerateIdAt(0);
        const id2 = page.hidEnumerateIdAt(1);
        const info1 = page.createDeviceInfo(id1);
        check(`${platform}: info1 vendor`, info1.vendorId, 0x054C);
        check(`${platform}: info1 product`, info1.productId, 0x0CE6);
        check(`${platform}: info1 name`, info1.productName, 'DualSense Test');
        check(`${platform}: info1 usage`, [info1.usagePage, info1.usage], [0x01, 0x05]);

        const info2 = page.createDeviceInfo(id2);
        check(`${platform}: empty collections safe`, [info2.usagePage, info2.usage, info2.inputReports], [0, 0, 0]);

        check(`${platform}: openPath`, page.openPath(id1), 1);
        await runPromises();
        check(`${platform}: device opened`, pad.opened, true);
        check(`${platform}: inputreport listener attached`, pad.listenerCount('inputreport'), 1);

        // Emit input report and read back (full and truncated)
        pad.emitInputReport(0x01, [0x10, 0x20, 0x30]);
        pad.emitInputReport(0x02, [0x40, 0x50, 0x60, 0x70]);
        check(`${platform}: read full`, page.readReport(id1, 8), { res: 4, out: [0x01, 0x10, 0x20, 0x30] });
        check(`${platform}: read clamped`, page.readReport(id1, 3), { res: 3, out: [0x02, 0x40, 0x50] });
        check(`${platform}: read empty`, page.readReport(id1, 8), { res: 0, out: [] });

        // Write output + feature reports
        check(`${platform}: writeReport`, page.writeReport(id1, 0x02, [0x99, 0x88]), 3);
        check(`${platform}: sentReports`, pad.sentReports, [{ reportId: 0x02, data: [0x99, 0x88] }]);
        check(`${platform}: sendFeature`, page.sendFeature(id1, 0x09, [0x77]), 2);
        check(`${platform}: sentFeatureReports`, pad.sentFeatureReports, [{ reportId: 0x09, data: [0x77] }]);

        // Async receiveFeatureReport + strictly clamped read (6 bytes response into 4-byte buffer!)
        check(`${platform}: getFeature first call starts async`, page.getFeature(id1, 0x05, 4), { res: -1, out: [] });
        await runPromises();
        check(`${platform}: getFeature second call clamped`, page.getFeature(id1, 0x05, 4), { res: 4, out: [0x05, 0xAA, 0xBB, 0xCC] });

        // Close removes listener so subsequent inputreport events do not queue or throw
        page.closePath(id1);
        await runPromises();
        check(`${platform}: listener removed on close`, pad.listenerCount('inputreport'), 0);
        check(`${platform}: device closed`, pad.opened, false);
        pad.emitInputReport(0x03, [0xFF]);
        check(`${platform}: read after close returns -1`, page.readReport(id1, 8).res, -1);

        page.hidExit();
        check(`${platform}: connect listener removed on exit`, page.hidListeners.get('connect').size, 0);
        check(`${platform}: disconnect listener removed on exit`, page.hidListeners.get('disconnect').size, 0);
    }
}

async function webhidLifecycleAndBounds() {
    // Browser without WebHID returns 0 cleanly
    const noHid = new WebHIDPage('wasm32', [], false);
    check('no WebHID returns 0', noHid.hidInit(), 0);

    // Hotplug connect/disconnect + bounded 64-report FIFO queue eviction
    const pad = new FakeWebHIDDevice({
        vendorId: 0x045E,
        productId: 0x02EA,
        productName: 'HotplugPad',
        collections: [{ usagePage: 0x01, usage: 0x05, inputReports: [1, 2, 3, 4, 5] }],
    });
    const page = new WebHIDPage('wasm32', []);
    check('hidInit ok', page.hidInit(), 1);
    await runPromises();
    check('initially empty', page.hidEnumerateCount(), 0);

    page.emitHidEvent('connect', pad);
    check('after connect count=1', page.hidEnumerateCount(), 1);
    const id = page.hidEnumerateIdAt(0);
    check('open hotplug device', page.openPath(id), 1);
    await runPromises();

    // Push 80 reports; queue cap is 64 so oldest 16 (0..15) must be evicted!
    for (let i = 0; i < 80; ++i) {
        pad.emitInputReport(0x01, [i]);
    }
    const first = page.readReport(id, 4);
    check('queue evicted oldest 16', first, { res: 2, out: [0x01, 16] });

    // Disconnect removes listener and invalidates handle
    page.emitHidEvent('disconnect', pad);
    check('listener cleaned up on disconnect', pad.listenerCount('inputreport'), 0);
    check('after disconnect count=0', page.hidEnumerateCount(), 0);
    check('read after disconnect returns -1', page.readReport(id, 4).res, -1);

    // Async open() vs close() race: closing while open() is still pending must close the device
    // once open() resolves instead of leaking it opened forever.
    let resolveSlowOpen = null;
    const slowPad = new FakeWebHIDDevice({
        vendorId: 0x054C,
        productId: 0x05C4,
        productName: 'SlowOpenPad',
        collections: [{ usagePage: 0x01, usage: 0x05, inputReports: [1] }],
    });
    slowPad.open = () => new Promise((resolve) => {
        slowPad.openCount++;
        resolveSlowOpen = () => {
            slowPad.opened = true;
            resolve();
        };
    });
    page.emitHidEvent('connect', slowPad);
    const slowId = page.hidEnumerateIdAt(0);
    check('open slow device starts async', page.openPath(slowId), 1);
    page.closePath(slowId);
    resolveSlowOpen();
    await runPromises();
    check('slow open after close does not leak device opened', slowPad.opened, false);
    check('slow open after close does not attach listener', slowPad.listenerCount('inputreport'), 0);

    // Stale open() rejection after close+reopen must NOT clobber the active reopened session.
    let rejectFirstOpen = null;
    let openAttempt = 0;
    const racePad = new FakeWebHIDDevice({
        vendorId: 0x054C,
        productId: 0x09CC,
        productName: 'ReopenRacePad',
        collections: [{ usagePage: 0x01, usage: 0x05, inputReports: [1] }],
    });
    racePad.open = () => {
        openAttempt++;
        if (openAttempt === 1) {
            return new Promise((_, reject) => {
                rejectFirstOpen = () => reject(new Error('transient open failure'));
            });
        }
        racePad.opened = true;
        return Promise.resolve();
    };
    page.emitHidEvent('connect', racePad);
    const raceId = page.hidEnumerateIdAt(1);
    check('first open queued', page.openPath(raceId), 1);
    page.closePath(raceId);
    check('second open succeeds', page.openPath(raceId), 1);
    await runPromises();
    rejectFirstOpen();
    await runPromises();
    racePad.emitInputReport(0x01, [0x42]);
    check('stale rejection did not kill reopened handle', page.readReport(raceId, 4), { res: 2, out: [0x01, 0x42] });

    page.hidExit();
}

const CASES = {
    clipboard_async_races: clipboardAsyncRaces,
    clipboard_wasm64: clipboardWasm64,
    close_audio_context: closeAudioContext,
    close_in_callback: closeInCallback,
    close_microphone: closeMicrophone,
    cursor_wasm64: cursorWasm64,
    destroy_window_after_file_drop: destroyWindowAfterFileDrop,
    destroy_window_during_file_drop: destroyWindowDuringFileDrop,
    dialog_wasm64: dialogWasm64,
    drop_complete_after_files: dropCompleteAfterFiles,
    drop_wasm64: dropWasm64,
    dummy_audio_wasm64: dummyAudioWasm64,
    microphone_allowed_after_close: microphoneAllowedAfterClose,
    start_wasm64: startWasm64,
    webhid_lifecycle_and_bounds: webhidLifecycleAndBounds,
    webhid_wasm64: webhidWasm64,
};

async function runCase(name) {
    try {
        await CASES[name]();
    } catch (e) {
        fail(`the test ends with ${e.stack}`);
    }
    console.log(`${name}: ${failures ? 'FAILED' : 'passed'}`);
    process.exitCode = failures ? 1 : 0;
}
