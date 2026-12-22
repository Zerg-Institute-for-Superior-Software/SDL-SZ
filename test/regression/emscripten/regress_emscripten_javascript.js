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

    malloc(size) {
        const address = this.top;
        this.top += (size + 15) & ~15;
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
        this.bytes.set(encoded, address);
        return address;
    }

    readString(address) {
        return new TextDecoder().decode(this.bytes.slice(address, this.bytes.indexOf(0, address)));
    }
}

// A web page with SDL. "globals" has everything that the JavaScript in the C files can see.
class Page {
    constructor(platform, globals) {
        this.platform = platform;
        this.heap = new Heap();
        this.globals = {
            Module: {},
            HEAP32: new Int32Array(this.heap.memory),
            UTF8ToString: (address) => this.heap.readString(address),
            stringToNewUTF8: (text) => this.heap.newString(text),
            _Emscripten_force_free: this.compiled('p', (address) => this.heap.free(address)),
            _SDL_free: this.compiled('p', (address) => this.heap.free(address)),
            _SDL_malloc: this.compiled('i', (size) => this.pointer(this.heap.malloc(size))),
            ...globals,
        };
        this.run('SDL_InitSubSystem', {});
        this.SDL3 = this.globals.Module.SDL3;
    }

    // A pointer the way that compiled C functions take and return it
    pointer(address) {
        return this.platform === 'wasm64' ? BigInt(address) : address;
    }

    // A compiled C function. "types" has a letter for each parameter: p for pointers, i for integers.
    compiled(types, callback) {
        return (...args) => callback(...args.map((arg, i) => {
            const expected = types[i] === 'p' ? typeof this.pointer(0) : 'number';
            if (typeof arg !== expected) {
                throw new TypeError(`Parameter ${i} is a ${typeof arg}, but it has to be a ${expected}`);
            }
            return Number(arg);
        }));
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
    close() { this.state = 'closed'; }
}

class AudioPage extends Page {
    constructor() {
        const prompts = [];
        const timers = new Set();
        super('wasm32', {
            AudioContext: FakeAudioContext,
            autoResumeAudioContext() {},
            clearInterval: (id) => timers.delete(id),
            dynCall() {},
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
            _Emscripten_SendDragEvent: send('pp', (event) => `position ${new Int32Array(this.heap.memory, event, 2).join(' ')}`),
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
            'sizeof (Emscripten_DropEvent)': 8,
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

const CASES = {
    close_audio_context: closeAudioContext,
    close_microphone: closeMicrophone,
    destroy_window_after_file_drop: destroyWindowAfterFileDrop,
    destroy_window_during_file_drop: destroyWindowDuringFileDrop,
    drop_complete_after_files: dropCompleteAfterFiles,
    drop_wasm64: dropWasm64,
    microphone_allowed_after_close: microphoneAllowedAfterClose,
};

async function runCase(name) {
    await CASES[name]();
    console.log(`${name}: ${failures ? 'FAILED' : 'passed'}`);
    process.exitCode = failures ? 1 : 0;
}
