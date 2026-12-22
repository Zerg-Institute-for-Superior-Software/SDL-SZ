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

function check(what, actual, expected) {
    actual = JSON.stringify(actual);
    expected = JSON.stringify(expected);
    if (actual !== expected) {
        ++failures;
        console.log(`check failed: ${what} is ${actual}, expected ${expected}`);
    }
}

// Lets the promises that have been resolved call their handlers
function runPromises() {
    return new Promise((resolve) => setImmediate(resolve));
}

// A web page with SDL. "globals" has everything that the JavaScript in the C files can see.
class Page {
    constructor(platform, globals) {
        this.platform = platform;
        this.globals = { Module: {}, ...globals };
        this.run('SDL_InitSubSystem', {});
        this.SDL3 = this.globals.Module.SDL3;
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

const CASES = {
    close_audio_context: closeAudioContext,
    close_microphone: closeMicrophone,
    microphone_allowed_after_close: microphoneAllowedAfterClose,
};

async function runCase(name) {
    await CASES[name]();
    console.log(`${name}: ${failures ? 'FAILED' : 'passed'}`);
    process.exitCode = failures ? 1 : 0;
}
