/**
 * Original code: automated SDL audio test written by Edgar Simo "bobbens"
 * New/updated tests: aschiffler at ferzkopp dot net
 */

/* quiet windows compiler warnings */
#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <math.h>
#include <stdio.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_memory.h"
#include "testautomation_suites.h"

static bool test_double_isfinite(double d)
{
    union {
        Uint64 u64;
        double d;
    } d_u;
    d_u.d = d;
    return (d_u.u64  & 0x7ff0000000000000ULL) != 0x7ff0000000000000ULL;
}

/* ================= Test Case Implementation ================== */

/* Fixture */

/* Number of times audioSetUp had to quit the audio subsystem */
static int g_audioInitCount;
/* Original SDL_HINT_AUDIO_DRIVER value before the test */
static bool g_hasOriginalAudioDriverHint;
static char g_originalAudioDriverHint[128];

static void restoreOriginalAudioDriverHint(void)
{
    if (g_hasOriginalAudioDriverHint) {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, g_originalAudioDriverHint);
    } else {
        SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
    }
}

static void initAudioSubSystem(void)
{
    /* Start SDL audio subsystem */
    bool ret = SDL_InitSubSystem(SDL_INIT_AUDIO);
    SDLTest_AssertPass("Call to SDL_InitSubSystem(SDL_INIT_AUDIO)");
    SDLTest_AssertCheck(ret == true, "Check result from SDL_InitSubSystem(SDL_INIT_AUDIO) (%s)", ret ? "" : SDL_GetError());
    if (!ret) {
        SDLTest_LogError("%s", SDL_GetError());
    }
}

static void SDLCALL audioSetUp(void **arg)
{
    const char *hint = SDL_GetHint(SDL_HINT_AUDIO_DRIVER);

    (void)arg;
    g_audioInitCount = 0;
    if (hint) {
        g_hasOriginalAudioDriverHint = true;
        SDL_strlcpy(g_originalAudioDriverHint, hint, sizeof(g_originalAudioDriverHint));
    } else {
        g_hasOriginalAudioDriverHint = false;
        g_originalAudioDriverHint[0] = '\0';
    }

    /* Stop any pre-existing SDL audio subsystem references so tests can switch drivers cleanly */
    while (SDL_WasInit(SDL_INIT_AUDIO)) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");
        g_audioInitCount += 1;
    }

    initAudioSubSystem();
}

static void SDLCALL audioTearDown(void *arg)
{
    (void)arg;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");

    restoreOriginalAudioDriverHint();

    /* Restore audio subsystem to its pre-test refcount */
    if (g_audioInitCount > 0) {
        int i;
        for (i = 0; i < g_audioInitCount; i++) {
            bool ret = SDL_InitSubSystem(SDL_INIT_AUDIO);
            SDLTest_AssertPass("Call to SDL_InitSubSystem(SDL_INIT_AUDIO)");
            SDLTest_AssertCheck(ret == true, "Check result from SDL_InitSubSystem(SDL_INIT_AUDIO) (%s)", ret ? "" : SDL_GetError());
        }
    }

    /* Remove a possibly created file from SDL disk writer audio driver; ignore errors */
    SDL_RemovePath("sdlaudio.raw");

    SDLTest_AssertPass("Cleanup of test files completed");
}

static bool ShouldSkipAudioDriver(const char *audioDriver, const char *hint)
{
    if (hint) {
        if (SDL_strcmp(audioDriver, hint) != 0) {
            return true;
        }
    } else if (SDL_strcmp(audioDriver, "jack") == 0) {
        // This fails if the audio server isn't running, so don't test it by default
        return true;
    }
    return false;
}

#if 0  /* !!! FIXME: maybe update this? */
/* Global counter for callback invocation */
static int g_audio_testCallbackCounter;

/* Global accumulator for total callback length */
static int g_audio_testCallbackLength;

/* Test callback function */
static void SDLCALL audio_testCallback(void *userdata, Uint8 *stream, int len)
{
    /* track that callback was called */
    g_audio_testCallbackCounter++;
    g_audio_testCallbackLength += len;
}
#endif

static SDL_AudioDeviceID g_audio_id = 0;

/* Test case functions */

/**
 * Stop and restart audio subsystem
 *
 * \sa SDL_QuitSubSystem
 * \sa SDL_InitSubSystem
 */
static int SDLCALL audio_quitInitAudioSubSystem(void *arg)
{
    /* Stop SDL audio subsystem */
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");

    /* Restart audio again */
    initAudioSubSystem();

    return TEST_COMPLETED;
}

/**
 * Start and stop audio directly
 *
 * \sa SDL_InitAudio
 * \sa SDL_QuitAudio
 */
static int SDLCALL audio_initQuitAudio(void *arg)
{
    int result;
    int i, iMax;
    const char *audioDriver;
    const char *hint = SDL_GetHint(SDL_HINT_AUDIO_DRIVER);

    /* Stop SDL audio subsystem */
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");

    /* Loop over all available audio drivers */
    iMax = SDL_GetNumAudioDrivers();
    SDLTest_AssertPass("Call to SDL_GetNumAudioDrivers()");
    SDLTest_AssertCheck(iMax > 0, "Validate number of audio drivers; expected: >0 got: %d", iMax);
    for (i = 0; i < iMax; i++) {
        audioDriver = SDL_GetAudioDriver(i);
        SDLTest_AssertPass("Call to SDL_GetAudioDriver(%d)", i);
        SDLTest_Assert(audioDriver != NULL, "Audio driver name is not NULL");
        SDLTest_AssertCheck(audioDriver[0] != '\0', "Audio driver name is not empty; got: %s", audioDriver); /* NOLINT(clang-analyzer-core.NullDereference): Checked for NULL above */

        if (ShouldSkipAudioDriver(audioDriver, hint)) {
            continue;
        }

        SDLTest_AssertCheck(!SDL_WasInit(SDL_INIT_AUDIO), "Validate audio subsystem not initialized");

        /* Call Init */
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, audioDriver);
        result = SDL_InitSubSystem(SDL_INIT_AUDIO);
        SDLTest_AssertPass("Call to SDL_InitSubSystem(SDL_INIT_AUDIO) with driver='%s'", audioDriver);
        SDLTest_AssertCheck(result == true, "Validate result value; expected: true got: %d", result);

        /* Call Quit */
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");
    }

    /* NULL driver specification */
    audioDriver = NULL;

    /* Call Init */
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, audioDriver);
    result = SDL_InitSubSystem(SDL_INIT_AUDIO);
    SDLTest_AssertPass("Call to SDL_AudioInit(NULL)");
    SDLTest_AssertCheck(result == true, "Validate result value; expected: true got: %d", result);

    /* Call Quit */
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");

    /* Restart audio again */
    restoreOriginalAudioDriverHint();
    initAudioSubSystem();

    return TEST_COMPLETED;
}

/**
 * Start, open, close and stop audio
 *
 * \sa SDL_InitAudio
 * \sa SDL_OpenAudioDevice
 * \sa SDL_CloseAudioDevice
 * \sa SDL_QuitAudio
 */
static int SDLCALL audio_initOpenCloseQuitAudio(void *arg)
{
    int result;
    int i, iMax, j, k;
    const char *audioDriver;
    SDL_AudioSpec desired;
    const char *hint = SDL_GetHint(SDL_HINT_AUDIO_DRIVER);

    /* Stop SDL audio subsystem */
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");

    /* Loop over all available audio drivers */
    iMax = SDL_GetNumAudioDrivers();
    SDLTest_AssertPass("Call to SDL_GetNumAudioDrivers()");
    SDLTest_AssertCheck(iMax > 0, "Validate number of audio drivers; expected: >0 got: %d", iMax);
    for (i = 0; i < iMax; i++) {
        audioDriver = SDL_GetAudioDriver(i);
        SDLTest_AssertPass("Call to SDL_GetAudioDriver(%d)", i);
        SDLTest_Assert(audioDriver != NULL, "Audio driver name is not NULL");
        SDLTest_AssertCheck(audioDriver[0] != '\0', "Audio driver name is not empty; got: %s", audioDriver); /* NOLINT(clang-analyzer-core.NullDereference): Checked for NULL above */

        if (ShouldSkipAudioDriver(audioDriver, hint)) {
            continue;
        }

        /* Change specs */
        for (j = 0; j < 2; j++) {
            SDLTest_AssertCheck(!SDL_WasInit(SDL_INIT_AUDIO), "Validate audio subsystem not initialized");

            /* Call Init */
            SDL_SetHint(SDL_HINT_AUDIO_DRIVER, audioDriver);
            result = SDL_InitSubSystem(SDL_INIT_AUDIO);
            SDLTest_AssertPass("Call to SDL_InitSubSystem(SDL_INIT_AUDIO) with driver='%s'", audioDriver);
            SDLTest_AssertCheck(result == true, "Validate result value; expected: true got: %d", result);

            /* Set spec */
            SDL_zero(desired);
            switch (j) {
            case 0:
                /* Set standard desired spec */
                desired.freq = 22050;
                desired.format = SDL_AUDIO_S16;
                desired.channels = 2;
                break;

            case 1:
                /* Set custom desired spec */
                desired.freq = 48000;
                desired.format = SDL_AUDIO_F32;
                desired.channels = 2;
                break;
            }

            /* Call Open (maybe multiple times) */
            {
                SDL_AudioDeviceID opened_ids[2] = { 0, 0 };

                for (k = 0; k <= j; k++) {
                    opened_ids[k] = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired);
                    if (k == 0) {
                        g_audio_id = opened_ids[k];
                    }
                    SDLTest_AssertPass("Call to SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, desired_spec_%d), call %d", j, k + 1);
                    SDLTest_AssertCheck(opened_ids[k] > 0, "Verify return value; expected: > 0, got: %" SDL_PRIu32, opened_ids[k]);
                }

                /* Call Close (matching each opened device) */
                for (k = 0; k <= j; k++) {
                    SDL_CloseAudioDevice(opened_ids[k]);
                    SDLTest_AssertPass("Call to SDL_CloseAudioDevice(), call %d", k + 1);
                }
            }

            /* Call Quit */
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");

        } /* spec loop */
    }     /* driver loop */

    /* Restart audio again */
    restoreOriginalAudioDriverHint();
    initAudioSubSystem();

    return TEST_COMPLETED;
}

/**
 * Pause and unpause audio
 *
 * \sa SDL_PauseAudioDevice
 * \sa SDL_PlayAudioDevice
 */
static int SDLCALL audio_pauseUnpauseAudio(void *arg)
{
    int iMax;
    int i, j /*, k, l*/;
    int result;
    const char *audioDriver;
    SDL_AudioSpec desired;
    const char *hint = SDL_GetHint(SDL_HINT_AUDIO_DRIVER);

    /* Stop SDL audio subsystem */
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");

    /* Loop over all available audio drivers */
    iMax = SDL_GetNumAudioDrivers();
    SDLTest_AssertPass("Call to SDL_GetNumAudioDrivers()");
    SDLTest_AssertCheck(iMax > 0, "Validate number of audio drivers; expected: >0 got: %d", iMax);
    for (i = 0; i < iMax; i++) {
        audioDriver = SDL_GetAudioDriver(i);
        SDLTest_AssertPass("Call to SDL_GetAudioDriver(%d)", i);
        SDLTest_Assert(audioDriver != NULL, "Audio driver name is not NULL");
        SDLTest_AssertCheck(audioDriver[0] != '\0', "Audio driver name is not empty; got: %s", audioDriver); /* NOLINT(clang-analyzer-core.NullDereference): Checked for NULL above */

        if (ShouldSkipAudioDriver(audioDriver, hint)) {
            continue;
        }

        /* Change specs */
        for (j = 0; j < 2; j++) {
            SDLTest_AssertCheck(!SDL_WasInit(SDL_INIT_AUDIO), "Validate audio subsystem not initialized");

            /* Call Init */
            SDL_SetHint(SDL_HINT_AUDIO_DRIVER, audioDriver);
            result = SDL_InitSubSystem(SDL_INIT_AUDIO);
            SDLTest_AssertPass("Call to SDL_InitSubSystem(SDL_INIT_AUDIO) with driver='%s'", audioDriver);
            SDLTest_AssertCheck(result == true, "Validate result value; expected: true got: %d", result);

            /* Set spec */
            SDL_zero(desired);
            switch (j) {
            case 0:
                /* Set standard desired spec */
                desired.freq = 22050;
                desired.format = SDL_AUDIO_S16;
                desired.channels = 2;
                break;

            case 1:
                /* Set custom desired spec */
                desired.freq = 48000;
                desired.format = SDL_AUDIO_F32;
                desired.channels = 2;
                break;
            }

            /* Call Open */
            g_audio_id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired);
            result = g_audio_id;
            SDLTest_AssertPass("Call to SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, desired_spec_%d)", j);
            SDLTest_AssertCheck(result > 0, "Verify return value; expected > 0 got: %d", result);

#if 0  /* !!! FIXME: maybe update this? */
            /* Start and stop audio multiple times */
            for (l = 0; l < 3; l++) {
                SDLTest_Log("Pause/Unpause iteration: %d", l + 1);

                /* Reset callback counters */
                g_audio_testCallbackCounter = 0;
                g_audio_testCallbackLength = 0;

                /* Un-pause audio to start playing (maybe multiple times) */
                for (k = 0; k <= j; k++) {
                    SDL_PlayAudioDevice(g_audio_id);
                    SDLTest_AssertPass("Call to SDL_PlayAudioDevice(g_audio_id), call %d", k + 1);
                }

                /* Wait for callback */
                int totalDelay = 0;
                do {
                    SDL_Delay(10);
                    totalDelay += 10;
                } while (g_audio_testCallbackCounter == 0 && totalDelay < 1000);
                SDLTest_AssertCheck(g_audio_testCallbackCounter > 0, "Verify callback counter; expected: >0 got: %d", g_audio_testCallbackCounter);
                SDLTest_AssertCheck(g_audio_testCallbackLength > 0, "Verify callback length; expected: >0 got: %d", g_audio_testCallbackLength);

                /* Pause audio to stop playing (maybe multiple times) */
                for (k = 0; k <= j; k++) {
                    const int pause_on = (k == 0) ? 1 : SDLTest_RandomIntegerInRange(99, 9999);
                    if (pause_on) {
                        SDL_PauseAudioDevice(g_audio_id);
                        SDLTest_AssertPass("Call to SDL_PauseAudioDevice(g_audio_id), call %d", k + 1);
                    } else {
                        SDL_PlayAudioDevice(g_audio_id);
                        SDLTest_AssertPass("Call to SDL_PlayAudioDevice(g_audio_id), call %d", k + 1);
                    }
                }

                /* Ensure callback is not called again */
                const int originalCounter = g_audio_testCallbackCounter;
                SDL_Delay(totalDelay + 10);
                SDLTest_AssertCheck(originalCounter == g_audio_testCallbackCounter, "Verify callback counter; expected: %d, got: %d", originalCounter, g_audio_testCallbackCounter);
            }
#endif

            /* Call Close */
            SDL_CloseAudioDevice(g_audio_id);
            SDLTest_AssertPass("Call to SDL_CloseAudioDevice()");

            /* Call Quit */
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");

        } /* spec loop */
    }     /* driver loop */

    /* Restart audio again */
    restoreOriginalAudioDriverHint();
    initAudioSubSystem();

    return TEST_COMPLETED;
}

/**
 * Enumerate and name available audio devices (playback and recording).
 *
 * \sa SDL_GetNumAudioDevices
 * \sa SDL_GetAudioDeviceName
 */
static int SDLCALL audio_enumerateAndNameAudioDevices(void *arg)
{
    int t;
    int i, n;
    const char *name;
    SDL_AudioDeviceID *devices;

    /* Iterate over types: t=0 playback device, t=1 recording device */
    for (t = 0; t < 2; t++) {
        /* Get number of devices. */
        devices = (t) ? SDL_GetAudioRecordingDevices(&n) : SDL_GetAudioPlaybackDevices(&n);
        SDLTest_AssertPass("Call to SDL_GetAudio%sDevices(%i)", (t) ? "Recording" : "Playback", t);
        SDLTest_Log("Number of %s devices < 0, reported as %i", (t) ? "recording" : "playback", n);
        SDLTest_AssertCheck(n >= 0, "Validate result is >= 0, got: %i", n);

        /* List devices. */
        if (n > 0) {
            SDLTest_AssertCheck(devices != NULL, "Validate devices is not NULL if n > 0");
            for (i = 0; i < n; i++) {
                name = SDL_GetAudioDeviceName(devices[i]);
                SDLTest_AssertPass("Call to SDL_GetAudioDeviceName(%i)", i);
                SDLTest_AssertCheck(name != NULL, "Verify result from SDL_GetAudioDeviceName(%i) is not NULL", i);
                if (name != NULL) {
                    SDLTest_AssertCheck(name[0] != '\0', "verify result from SDL_GetAudioDeviceName(%i) is not empty, got: '%s'", i, name);
                }
            }
        }
        SDL_free(devices);
    }

    return TEST_COMPLETED;
}

/**
 * Negative tests around enumeration and naming of audio devices.
 *
 * \sa SDL_GetNumAudioDevices
 * \sa SDL_GetAudioDeviceName
 */
static int SDLCALL audio_enumerateAndNameAudioDevicesNegativeTests(void *arg)
{
    return TEST_COMPLETED;  /* nothing in here atm since these interfaces changed in SDL3. */
}

/**
 * Checks available audio driver names.
 *
 * \sa SDL_GetNumAudioDrivers
 * \sa SDL_GetAudioDriver
 */
static int SDLCALL audio_printAudioDrivers(void *arg)
{
    int i, n;
    const char *name;

    /* Get number of drivers */
    n = SDL_GetNumAudioDrivers();
    SDLTest_AssertPass("Call to SDL_GetNumAudioDrivers()");
    SDLTest_AssertCheck(n >= 0, "Verify number of audio drivers >= 0, got: %i", n);

    /* List drivers. */
    if (n > 0) {
        for (i = 0; i < n; i++) {
            name = SDL_GetAudioDriver(i);
            SDLTest_AssertPass("Call to SDL_GetAudioDriver(%i)", i);
            SDLTest_AssertCheck(name != NULL, "Verify returned name is not NULL");
            if (name != NULL) {
                SDLTest_AssertCheck(name[0] != '\0', "Verify returned name is not empty, got: '%s'", name);
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 * Checks current audio driver name with initialized audio.
 *
 * \sa SDL_GetCurrentAudioDriver
 */
static int SDLCALL audio_printCurrentAudioDriver(void *arg)
{
    /* Check current audio driver */
    const char *name = SDL_GetCurrentAudioDriver();
    SDLTest_AssertPass("Call to SDL_GetCurrentAudioDriver()");
    SDLTest_AssertCheck(name != NULL, "Verify returned name is not NULL");
    if (name != NULL) {
        SDLTest_AssertCheck(name[0] != '\0', "Verify returned name is not empty, got: '%s'", name);
    }

    return TEST_COMPLETED;
}

/* Definition of all formats, channels, and frequencies used to test audio conversions */
static SDL_AudioFormat g_audioFormats[] = {
    SDL_AUDIO_S8, SDL_AUDIO_U8,
    SDL_AUDIO_S16LE, SDL_AUDIO_S16BE,
    SDL_AUDIO_S32LE, SDL_AUDIO_S32BE,
    SDL_AUDIO_F32LE, SDL_AUDIO_F32BE
};
static const char *g_audioFormatsVerbose[] = {
    "SDL_AUDIO_S8", "SDL_AUDIO_U8",
    "SDL_AUDIO_S16LE", "SDL_AUDIO_S16BE",
    "SDL_AUDIO_S32LE", "SDL_AUDIO_S32BE",
    "SDL_AUDIO_F32LE", "SDL_AUDIO_F32BE"
};
static SDL_AudioFormat g_invalidAudioFormats[] = {
    (SDL_AudioFormat)SDL_DEFINE_AUDIO_FORMAT(SDL_AUDIO_MASK_SIGNED, SDL_AUDIO_MASK_BIG_ENDIAN, SDL_AUDIO_MASK_FLOAT, SDL_AUDIO_MASK_BITSIZE)
};
static const char *g_invalidAudioFormatsVerbose[] = {
    "SDL_AUDIO_UNKNOWN"
};
static const int g_numAudioFormats = SDL_arraysize(g_audioFormats);
static const int g_numInvalidAudioFormats = SDL_arraysize(g_invalidAudioFormats);
static Uint8 g_audioChannels[] = { 1, 2, 4, 6 };
static const int g_numAudioChannels = SDL_arraysize(g_audioChannels);
static int g_audioFrequencies[] = { 11025, 22050, 44100, 48000 };
static const int g_numAudioFrequencies = SDL_arraysize(g_audioFrequencies);

/* Verify the audio formats are laid out as expected */
SDL_COMPILE_TIME_ASSERT(SDL_AUDIO_U8_FORMAT, SDL_AUDIO_U8 == SDL_AUDIO_BITSIZE(8));
SDL_COMPILE_TIME_ASSERT(SDL_AUDIO_S8_FORMAT, SDL_AUDIO_S8 == (SDL_AUDIO_BITSIZE(8) | SDL_AUDIO_MASK_SIGNED));
SDL_COMPILE_TIME_ASSERT(SDL_AUDIO_S16LE_FORMAT, SDL_AUDIO_S16LE == (SDL_AUDIO_BITSIZE(16) | SDL_AUDIO_MASK_SIGNED));
SDL_COMPILE_TIME_ASSERT(SDL_AUDIO_S16BE_FORMAT, SDL_AUDIO_S16BE == (SDL_AUDIO_S16LE | SDL_AUDIO_MASK_BIG_ENDIAN));
SDL_COMPILE_TIME_ASSERT(SDL_AUDIO_S32LE_FORMAT, SDL_AUDIO_S32LE == (SDL_AUDIO_BITSIZE(32) | SDL_AUDIO_MASK_SIGNED));
SDL_COMPILE_TIME_ASSERT(SDL_AUDIO_S32BE_FORMAT, SDL_AUDIO_S32BE == (SDL_AUDIO_S32LE | SDL_AUDIO_MASK_BIG_ENDIAN));
SDL_COMPILE_TIME_ASSERT(SDL_AUDIO_F32LE_FORMAT, SDL_AUDIO_F32LE == (SDL_AUDIO_BITSIZE(32) | SDL_AUDIO_MASK_FLOAT | SDL_AUDIO_MASK_SIGNED));
SDL_COMPILE_TIME_ASSERT(SDL_AUDIO_F32BE_FORMAT, SDL_AUDIO_F32BE == (SDL_AUDIO_F32LE | SDL_AUDIO_MASK_BIG_ENDIAN));

/**
 * Call to SDL_GetAudioFormatName
 *
 * \sa SDL_GetAudioFormatName
 */
static int SDLCALL audio_getAudioFormatName(void *arg)
{
    const char *error;
    int i;
    SDL_AudioFormat format;
    const char *result;

    /* audio formats */
    for (i = 0; i < g_numAudioFormats; i++) {
        format = g_audioFormats[i];
        SDLTest_Log("Audio Format: %s (%d)", g_audioFormatsVerbose[i], (int)format);

        /* Get name of format */
        result = SDL_GetAudioFormatName(format);
        SDLTest_AssertPass("Call to SDL_GetAudioFormatName()");
        SDLTest_AssertCheck(result != NULL, "Verify result is not NULL");
        if (result != NULL) {
            SDLTest_AssertCheck(result[0] != '\0', "Verify result is non-empty");
            SDLTest_AssertCheck(SDL_strcmp(result, g_audioFormatsVerbose[i]) == 0,
                                "Verify result text; expected: %s, got %s", g_audioFormatsVerbose[i], result);
        }
    }

    /* Negative cases */

    /* Invalid Formats */
    SDL_ClearError();
    SDLTest_AssertPass("Call to SDL_ClearError()");
    for (i = 0; i < g_numInvalidAudioFormats; i++) {
        format = g_invalidAudioFormats[i];
        result = SDL_GetAudioFormatName(format);
        SDLTest_AssertPass("Call to SDL_GetAudioFormatName(%d)", (int)format);
        SDLTest_AssertCheck(result != NULL, "Verify result is not NULL");
        if (result != NULL) {
            SDLTest_AssertCheck(result[0] != '\0',
                                "Verify result is non-empty; got: %s", result);
            SDLTest_AssertCheck(SDL_strcmp(result, g_invalidAudioFormatsVerbose[i]) == 0,
                                "Validate name is UNKNOWN, expected: '%s', got: '%s'", g_invalidAudioFormatsVerbose[i], result);
        }
        error = SDL_GetError();
        SDLTest_AssertPass("Call to SDL_GetError()");
        SDLTest_AssertCheck(error == NULL || error[0] == '\0', "Validate that error message is empty");
    }

    return TEST_COMPLETED;
}

/**
 * Builds various audio conversion structures
 *
 * \sa SDL_CreateAudioStream
 */
static int SDLCALL audio_buildAudioStream(void *arg)
{
    SDL_AudioStream *stream;
    SDL_AudioSpec spec1;
    SDL_AudioSpec spec2;
    int i, ii, j, jj, k, kk;

    SDL_zero(spec1);
    SDL_zero(spec2);

    /* Call Quit */
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");

    /* No conversion needed */
    spec1.format = SDL_AUDIO_S16LE;
    spec1.channels = 2;
    spec1.freq = 22050;
    stream = SDL_CreateAudioStream(&spec1, &spec1);
    SDLTest_AssertPass("Call to SDL_CreateAudioStream(spec1 ==> spec1)");
    SDLTest_AssertCheck(stream != NULL, "Verify stream value; expected: != NULL, got: %p", stream);
    SDL_DestroyAudioStream(stream);

    /* Typical conversion */
    spec1.format = SDL_AUDIO_S8;
    spec1.channels = 1;
    spec1.freq = 22050;
    spec2.format = SDL_AUDIO_S16LE;
    spec2.channels = 2;
    spec2.freq = 44100;
    stream = SDL_CreateAudioStream(&spec1, &spec2);
    SDLTest_AssertPass("Call to SDL_CreateAudioStream(spec1 ==> spec2)");
    SDLTest_AssertCheck(stream != NULL, "Verify stream value; expected: != NULL, got: %p", stream);
    SDL_DestroyAudioStream(stream);

    /* All source conversions with random conversion targets, allow 'null' conversions */
    for (i = 0; i < g_numAudioFormats; i++) {
        for (j = 0; j < g_numAudioChannels; j++) {
            for (k = 0; k < g_numAudioFrequencies; k++) {
                spec1.format = g_audioFormats[i];
                spec1.channels = g_audioChannels[j];
                spec1.freq = g_audioFrequencies[k];
                ii = SDLTest_RandomIntegerInRange(0, g_numAudioFormats - 1);
                jj = SDLTest_RandomIntegerInRange(0, g_numAudioChannels - 1);
                kk = SDLTest_RandomIntegerInRange(0, g_numAudioFrequencies - 1);
                spec2.format = g_audioFormats[ii];
                spec2.channels = g_audioChannels[jj];
                spec2.freq = g_audioFrequencies[kk];
                stream = SDL_CreateAudioStream(&spec1, &spec2);

                SDLTest_AssertPass("Call to SDL_CreateAudioStream(format[%i]=%s(%i),channels[%i]=%i,freq[%i]=%i ==> format[%i]=%s(%i),channels[%i]=%i,freq[%i]=%i)",
                                   i, g_audioFormatsVerbose[i], (int)spec1.format, j, spec1.channels, k, spec1.freq, ii, g_audioFormatsVerbose[ii], (int)spec2.format, jj, spec2.channels, kk, spec2.freq);
                SDLTest_AssertCheck(stream != NULL, "Verify stream value; expected: != NULL, got: %p", stream);
                if (stream == NULL) {
                    SDLTest_LogError("%s", SDL_GetError());
                }
                SDL_DestroyAudioStream(stream);
            }
        }
    }

    /* Restart audio again */
    audioSetUp(NULL);

    return TEST_COMPLETED;
}

/**
 * Checks calls with invalid input to SDL_CreateAudioStream
 *
 * \sa SDL_CreateAudioStream
 */
static int SDLCALL audio_buildAudioStreamNegative(void *arg)
{
    const char *error;
    SDL_AudioStream *stream;
    SDL_AudioSpec spec1;
    SDL_AudioSpec spec2;
    int i;
    char message[256];

    SDL_zero(spec1);
    SDL_zero(spec2);

    /* Valid format */
    spec1.format = SDL_AUDIO_S8;
    spec1.channels = 1;
    spec1.freq = 22050;
    spec2.format = SDL_AUDIO_S16LE;
    spec2.channels = 2;
    spec2.freq = 44100;

    SDL_ClearError();
    SDLTest_AssertPass("Call to SDL_ClearError()");

    /* Invalid conversions */
    for (i = 1; i < 64; i++) {
        /* Valid format to start with */
        spec1.format = SDL_AUDIO_S8;
        spec1.channels = 1;
        spec1.freq = 22050;
        spec2.format = SDL_AUDIO_S16LE;
        spec2.channels = 2;
        spec2.freq = 44100;

        SDL_ClearError();
        SDLTest_AssertPass("Call to SDL_ClearError()");

        /* Set various invalid format inputs */
        SDL_strlcpy(message, "Invalid: ", 256);
        if (i & 1) {
            SDL_strlcat(message, " spec1.format", 256);
            spec1.format = 0;
        }
        if (i & 2) {
            SDL_strlcat(message, " spec1.channels", 256);
            spec1.channels = 0;
        }
        if (i & 4) {
            SDL_strlcat(message, " spec1.freq", 256);
            spec1.freq = 0;
        }
        if (i & 8) {
            SDL_strlcat(message, " spec2.format", 256);
            spec2.format = 0;
        }
        if (i & 16) {
            SDL_strlcat(message, " spec2.channels", 256);
            spec2.channels = 0;
        }
        if (i & 32) {
            SDL_strlcat(message, " spec2.freq", 256);
            spec2.freq = 0;
        }
        SDLTest_Log("%s", message);
        stream = SDL_CreateAudioStream(&spec1, &spec2);
        SDLTest_AssertPass("Call to SDL_CreateAudioStream(spec1 ==> spec2)");
        SDLTest_AssertCheck(stream == NULL, "Verify stream value; expected: NULL, got: %p", stream);
        error = SDL_GetError();
        SDLTest_AssertPass("Call to SDL_GetError()");
        SDLTest_AssertCheck(error != NULL && error[0] != '\0', "Validate that error message was not NULL or empty");
        SDL_DestroyAudioStream(stream);
    }

    SDL_ClearError();
    SDLTest_AssertPass("Call to SDL_ClearError()");

    return TEST_COMPLETED;
}

/**
 * Checks current audio status.
 *
 * \sa SDL_GetAudioDeviceStatus
 */
static int SDLCALL audio_getAudioStatus(void *arg)
{
    return TEST_COMPLETED;  /* no longer a thing in SDL3. */
}

/**
 * Opens, checks current audio status, and closes a device.
 *
 * \sa SDL_GetAudioStatus
 */
static int SDLCALL audio_openCloseAndGetAudioStatus(void *arg)
{
    return TEST_COMPLETED;  /* not a thing in SDL3. */
}

/**
 * Locks and unlocks open audio device.
 *
 * \sa SDL_LockAudioDevice
 * \sa SDL_UnlockAudioDevice
 */
static int SDLCALL audio_lockUnlockOpenAudioDevice(void *arg)
{
    return TEST_COMPLETED;  /* not a thing in SDL3 */
}

/**
 * Convert audio using various conversion structures
 *
 * \sa SDL_CreateAudioStream
 */
static int SDLCALL audio_convertAudio(void *arg)
{
    SDL_AudioStream *stream;
    SDL_AudioSpec spec1;
    SDL_AudioSpec spec2;
    int c;
    char message[128];
    int i, ii, j, jj, k, kk;

    SDL_zero(spec1);
    SDL_zero(spec2);

    /* Iterate over bitmask that determines which parameters are modified in the conversion */
    for (c = 1; c < 8; c++) {
        SDL_strlcpy(message, "Changing:", 128);
        if (c & 1) {
            SDL_strlcat(message, " Format", 128);
        }
        if (c & 2) {
            SDL_strlcat(message, " Channels", 128);
        }
        if (c & 4) {
            SDL_strlcat(message, " Frequencies", 128);
        }
        SDLTest_Log("%s", message);
        /* All source conversions with random conversion targets */
        for (i = 0; i < g_numAudioFormats; i++) {
            for (j = 0; j < g_numAudioChannels; j++) {
                for (k = 0; k < g_numAudioFrequencies; k++) {
                    spec1.format = g_audioFormats[i];
                    spec1.channels = g_audioChannels[j];
                    spec1.freq = g_audioFrequencies[k];

                    /* Ensure we have a different target format */
                    do {
                        if (c & 1) {
                            ii = SDLTest_RandomIntegerInRange(0, g_numAudioFormats - 1);
                        } else {
                            ii = 1;
                        }
                        if (c & 2) {
                            jj = SDLTest_RandomIntegerInRange(0, g_numAudioChannels - 1);
                        } else {
                            jj = j;
                        }
                        if (c & 4) {
                            kk = SDLTest_RandomIntegerInRange(0, g_numAudioFrequencies - 1);
                        } else {
                            kk = k;
                        }
                    } while ((i == ii) && (j == jj) && (k == kk));
                    spec2.format = g_audioFormats[ii];
                    spec2.channels = g_audioChannels[jj];
                    spec2.freq = g_audioFrequencies[kk];

                    stream = SDL_CreateAudioStream(&spec1, &spec2);
                    SDLTest_AssertPass("Call to SDL_CreateAudioStream(format[%i]=%s(%i),channels[%i]=%i,freq[%i]=%i ==> format[%i]=%s(%i),channels[%i]=%i,freq[%i]=%i)",
                                       i, g_audioFormatsVerbose[i], (int)spec1.format, j, spec1.channels, k, spec1.freq, ii, g_audioFormatsVerbose[ii], (int)spec2.format, jj, spec2.channels, kk, spec2.freq);
                    SDLTest_AssertCheck(stream != NULL, "Verify stream value; expected: != NULL, got: %p", stream);
                    if (stream == NULL) {
                        SDLTest_LogError("%s", SDL_GetError());
                    } else {
                        Uint8 *dst_buf = NULL, *src_buf = NULL;
                        int dst_len = 0, src_len = 0, real_dst_len = 0;
                        int l = 64, m;
                        int src_framesize, dst_framesize;
                        int src_silence, dst_silence;

                        src_framesize = SDL_AUDIO_FRAMESIZE(spec1);
                        dst_framesize = SDL_AUDIO_FRAMESIZE(spec2);

                        src_len = l * src_framesize;
                        SDLTest_Log("Creating dummy sample buffer of %i length (%i bytes)", l, src_len);
                        src_buf = (Uint8 *)SDL_malloc(src_len);
                        SDLTest_AssertCheck(src_buf != NULL, "Check src data buffer to convert is not NULL");
                        if (src_buf == NULL) {
                            SDL_DestroyAudioStream(stream);
                            return TEST_ABORTED;
                        }

                        src_silence = SDL_GetSilenceValueForFormat(spec1.format);
                        SDL_memset(src_buf, src_silence, src_len);

                        dst_len = ((int)((((Sint64)l * spec2.freq) - 1) / spec1.freq) + 1) * dst_framesize;
                        dst_buf = (Uint8 *)SDL_malloc(dst_len);
                        SDLTest_AssertCheck(dst_buf != NULL, "Check dst data buffer to convert is not NULL");
                        if (dst_buf == NULL) {
                            SDL_DestroyAudioStream(stream);
                            SDL_free(src_buf);
                            return TEST_ABORTED;
                        }

                        real_dst_len = SDL_GetAudioStreamAvailable(stream);
                        SDLTest_AssertCheck(0 == real_dst_len, "Verify available (pre-put); expected: %i; got: %i", 0, real_dst_len);

                        /* Run the audio converter */
                        if (!SDL_PutAudioStreamData(stream, src_buf, src_len) ||
                            !SDL_FlushAudioStream(stream)) {
                            SDL_DestroyAudioStream(stream);
                            SDL_free(src_buf);
                            SDL_free(dst_buf);
                            return TEST_ABORTED;
                        }

                        real_dst_len = SDL_GetAudioStreamAvailable(stream);
                        SDLTest_AssertCheck(dst_len == real_dst_len, "Verify available (post-put); expected: %i; got: %i", dst_len, real_dst_len);

                        real_dst_len = SDL_GetAudioStreamData(stream, dst_buf, dst_len);
                        SDLTest_AssertCheck(dst_len == real_dst_len, "Verify result value; expected: %i; got: %i", dst_len, real_dst_len);
                        if (dst_len != real_dst_len) {
                            SDL_DestroyAudioStream(stream);
                            SDL_free(src_buf);
                            SDL_free(dst_buf);
                            return TEST_ABORTED;
                        }

                        real_dst_len = SDL_GetAudioStreamAvailable(stream);
                        SDLTest_AssertCheck(0 == real_dst_len, "Verify available (post-get); expected: %i; got: %i", 0, real_dst_len);

                        dst_silence = SDL_GetSilenceValueForFormat(spec2.format);

                        for (m = 0; m < dst_len; ++m) {
                            if (dst_buf[m] != dst_silence) {
                                SDLTest_LogError("Output buffer is not silent");
                                SDL_DestroyAudioStream(stream);
                                SDL_free(src_buf);
                                SDL_free(dst_buf);
                                return TEST_ABORTED;
                            }
                        }

                        SDL_DestroyAudioStream(stream);
                        /* Free converted buffer */
                        SDL_free(src_buf);
                        SDL_free(dst_buf);
                    }
                }
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 * Opens, checks current connected status, and closes a device.
 *
 * \sa SDL_AudioDeviceConnected
 */
static int SDLCALL audio_openCloseAudioDeviceConnected(void *arg)
{
    return TEST_COMPLETED;  /* not a thing in SDL3. */
}

static double sine_wave_sample(const Sint64 idx, const Sint64 rate, const Sint64 freq, const double phase)
{
  /* Using integer modulo to avoid precision loss caused by large floating
   * point numbers. Sint64 is needed for the large integer multiplication.
   * The integers are assumed to be non-negative so that modulo is always
   * non-negative.
   *   sin(i / rate * freq * 2 * PI + phase)
   * = sin(mod(i / rate * freq, 1) * 2 * PI + phase)
   * = sin(mod(i * freq, rate) / rate * 2 * PI + phase) */
  return SDL_sin(((double)(idx * freq % rate)) / ((double)rate) * (SDL_PI_D * 2) + phase);
}

/* Split the data into randomly sized chunks */
static int put_audio_data_split(SDL_AudioStream* stream, const void* buf, int len)
{
  SDL_AudioSpec spec;
  int frame_size;
  int ret = SDL_GetAudioStreamFormat(stream, &spec, NULL);

  if (!ret) {
      return -1;
  }

  frame_size = SDL_AUDIO_FRAMESIZE(spec);

  while (len > 0) {
    int n = SDLTest_RandomIntegerInRange(1, 10000) * frame_size;
    n = SDL_min(n, len);
    ret = SDL_PutAudioStreamData(stream, buf, n);

    if (!ret) {
        return -1;
    }

    buf = ((const Uint8*) buf) + n;
    len -= n;
  }

  return 0;
}

/* Read the data in randomly sized chunks */
static int get_audio_data_split(SDL_AudioStream* stream, void* buf, int len) {
  SDL_AudioSpec spec;
  int frame_size;
  int ret = SDL_GetAudioStreamFormat(stream, NULL, &spec);
  int total = 0;

  if (!ret) {
      return -1;
  }

  frame_size = SDL_AUDIO_FRAMESIZE(spec);

  while (len > 0) {
    int n = SDLTest_RandomIntegerInRange(1, 10000) * frame_size;
    n = SDL_min(n, len);

    ret = SDL_GetAudioStreamData(stream, buf, n);

    if (ret <= 0) {
        return total ? total : -1;
    }

    buf = ((Uint8*) buf) + ret;
    total += ret;
    len -= ret;
  }

  return total;
}

/* Convert the data in chunks, putting/getting randomly sized chunks until finished */
static int convert_audio_chunks(SDL_AudioStream* stream, const void* src, int srclen, void* dst, int dstlen)
{
    SDL_AudioSpec src_spec, dst_spec;
    int src_frame_size, dst_frame_size;
    int total_in = 0, total_out = 0;
    int ret = SDL_GetAudioStreamFormat(stream, &src_spec, &dst_spec);

    if (!ret) {
        return -1;
    }

    src_frame_size = SDL_AUDIO_FRAMESIZE(src_spec);
    dst_frame_size = SDL_AUDIO_FRAMESIZE(dst_spec);

    while ((total_in < srclen) || (total_out < dstlen)) {
        /* Make sure we put in more than the padding frames so we get non-zero output */
        const int RESAMPLER_MAX_PADDING_FRAMES = 7; /* Should match RESAMPLER_MAX_PADDING_FRAMES in SDL */
        int to_put = SDLTest_RandomIntegerInRange(RESAMPLER_MAX_PADDING_FRAMES + 1, 40000) * src_frame_size;
        int to_get = SDLTest_RandomIntegerInRange(1, (int)((40000.0f * dst_spec.freq) / src_spec.freq)) * dst_frame_size;
        to_put = SDL_min(to_put, srclen - total_in);
        to_get = SDL_min(to_get, dstlen - total_out);

        if (to_put)
        {
            ret = put_audio_data_split(stream, (const Uint8*)(src) + total_in, to_put);

            if (ret < 0) {
                return total_out ? total_out : ret;
            }

            total_in += to_put;

            if (total_in == srclen) {
                ret = SDL_FlushAudioStream(stream);

                if (!ret) {
                    return total_out ? total_out : -1;
                }
            }
        }

        if (to_get)
        {
            ret = get_audio_data_split(stream, (Uint8*)(dst) + total_out, to_get);

            if ((ret == 0) && (total_in == srclen)) {
                ret = -1;
            }

            if (ret < 0) {
                return total_out ? total_out : ret;
            }

            total_out += ret;
        }
    }

    return total_out;
}

/**
 * Check signal-to-noise ratio and maximum error of audio resampling.
 *
 * \sa https://wiki.libsdl.org/SDL_CreateAudioStream
 * \sa https://wiki.libsdl.org/SDL_DestroyAudioStream
 * \sa https://wiki.libsdl.org/SDL_PutAudioStreamData
 * \sa https://wiki.libsdl.org/SDL_FlushAudioStream
 * \sa https://wiki.libsdl.org/SDL_GetAudioStreamData
 */
static int SDLCALL audio_resampleLoss(void *arg)
{
  /* Note: always test long input time (>= 5s from experience) in some test
   * cases because an improper implementation may suffer from low resampling
   * precision with long input due to e.g. doing subtraction with large floats. */
  struct test_spec_t {
    int time;
    int freq;
    double phase;
    int rate_in;
    int rate_out;
    double signal_to_noise;
    double max_error;
  } test_specs[] = {
    { 50, 440, 0, 44100, 48000, 80, 0.0010 },
    { 50, 5000, SDL_PI_D / 2, 20000, 10000, 999, 0.0001 },
    { 50, 440, 0, 22050, 96000, 79, 0.0120 },
    { 50, 440, 0, 96000, 22050, 80, 0.0002 },
    { 0 }
  };

  int spec_idx = 0;
  int min_channels = 1;
  int max_channels = 1 /*8*/;
  int num_channels = min_channels;

  for (spec_idx = 0; test_specs[spec_idx].time > 0;) {
    const struct test_spec_t *spec = &test_specs[spec_idx];
    const int frames_in = spec->time * spec->rate_in;
    const int frames_target = spec->time * spec->rate_out;
    const int len_in = (frames_in * num_channels) * (int)sizeof(float);
    const int len_target = (frames_target * num_channels) * (int)sizeof(float);
    const int max_target = len_target * 2;

    SDL_AudioSpec tmpspec1, tmpspec2;
    Uint64 tick_beg = 0;
    Uint64 tick_end = 0;
    int i = 0;
    int j = 0;
    SDL_AudioStream *stream = NULL;
    float *buf_in = NULL;
    float *buf_out = NULL;
    int len_out = 0;
    double max_error = 0;
    double sum_squared_error = 0;
    double sum_squared_value = 0;
    double signal_to_noise = 0;

    SDL_zero(tmpspec1);
    SDL_zero(tmpspec2);

    SDLTest_AssertPass("Test resampling of %i s %i Hz %f phase sine wave from sampling rate of %i Hz to %i Hz",
                       spec->time, spec->freq, spec->phase, spec->rate_in, spec->rate_out);

    tmpspec1.format = SDL_AUDIO_F32;
    tmpspec1.channels = num_channels;
    tmpspec1.freq = spec->rate_in;
    tmpspec2.format = SDL_AUDIO_F32;
    tmpspec2.channels = num_channels;
    tmpspec2.freq = spec->rate_out;
    stream = SDL_CreateAudioStream(&tmpspec1, &tmpspec2);
    SDLTest_AssertPass("Call to SDL_CreateAudioStream(SDL_AUDIO_F32, %i, %i, SDL_AUDIO_F32, %i, %i)", num_channels, spec->rate_in, num_channels, spec->rate_out);
    SDLTest_AssertCheck(stream != NULL, "Expected SDL_CreateAudioStream to succeed.");
    if (stream == NULL) {
      return TEST_ABORTED;
    }

    buf_in = (float *)SDL_malloc(len_in);
    SDLTest_AssertCheck(buf_in != NULL, "Expected input buffer to be created.");
    if (buf_in == NULL) {
      SDL_DestroyAudioStream(stream);
      return TEST_ABORTED;
    }

    for (i = 0; i < frames_in; ++i) {
      float f = (float)sine_wave_sample(i, spec->rate_in, spec->freq, spec->phase);
      for (j = 0; j < num_channels; ++j) {
        *(buf_in + (i * num_channels) + j) = f;
      }
    }

    tick_beg = SDL_GetPerformanceCounter();

    buf_out = (float *)SDL_malloc(max_target);
    SDLTest_AssertCheck(buf_out != NULL, "Expected output buffer to be created.");
    if (buf_out == NULL) {
      SDL_DestroyAudioStream(stream);
      SDL_free(buf_in);
      return TEST_ABORTED;
    }

    len_out = convert_audio_chunks(stream, buf_in, len_in, buf_out, max_target);
    SDLTest_AssertPass("Call to convert_audio_chunks(stream, buf_in, %i, buf_out, %i)", len_in, len_target);
    SDLTest_AssertCheck(len_out == len_target, "Expected output length to be %i, got %i.",
                        len_target, len_out);
    SDL_free(buf_in);
    if (len_out != len_target) {
      SDL_DestroyAudioStream(stream);
      SDL_free(buf_out);
      return TEST_ABORTED;
    }

    tick_end = SDL_GetPerformanceCounter();
    SDLTest_Log("Resampling used %f seconds.", ((double)(tick_end - tick_beg)) / SDL_GetPerformanceFrequency());

    for (i = 0; i < frames_target; ++i) {
        const double target = sine_wave_sample(i, spec->rate_out, spec->freq, spec->phase);
        for (j = 0; j < num_channels; ++j) {
            const float output = *(buf_out + (i * num_channels) + j);
            const double error = SDL_fabs(target - output);
            max_error = SDL_max(max_error, error);
            sum_squared_error += error * error;
            sum_squared_value += target * target;
        }
    }
    SDL_DestroyAudioStream(stream);
    SDL_free(buf_out);
    signal_to_noise = 10 * SDL_log10(sum_squared_value / sum_squared_error); /* decibel */
    SDLTest_AssertCheck(test_double_isfinite(sum_squared_value), "Sum of squared target should be finite.");
    SDLTest_AssertCheck(test_double_isfinite(sum_squared_error), "Sum of squared error should be finite.");
    /* Infinity is theoretically possible when there is very little to no noise */
    SDLTest_AssertCheck(!ISNAN(signal_to_noise), "Signal-to-noise ratio should not be NaN.");
    SDLTest_AssertCheck(test_double_isfinite(max_error), "Maximum conversion error should be finite.");
    SDLTest_AssertCheck(signal_to_noise >= spec->signal_to_noise, "Conversion signal-to-noise ratio %f dB should be no less than %f dB.",
                        signal_to_noise, spec->signal_to_noise);
    SDLTest_AssertCheck(max_error <= spec->max_error, "Maximum conversion error %f should be no more than %f.",
                        max_error, spec->max_error);

    if (++num_channels > max_channels) {
        num_channels = min_channels;
        ++spec_idx;
    }
  }

  return TEST_COMPLETED;
}

/**
 * Check accuracy converting between audio formats.
 *
 * \sa SDL_ConvertAudioSamples
 */
static int SDLCALL audio_convertAccuracy(void *arg)
{
    static SDL_AudioFormat formats[] = { SDL_AUDIO_S8, SDL_AUDIO_U8, SDL_AUDIO_S16, SDL_AUDIO_S32 };
    static const char* format_names[] = { "S8", "U8", "S16", "S32" };

    int src_num = 65537 + 2048 + 48 + 256 + 100000;
    int src_len = src_num * sizeof(float);
    float* src_data = SDL_malloc(src_len);
    int i, j;

    SDLTest_AssertCheck(src_data != NULL, "Expected source buffer to be created.");
    if (src_data == NULL) {
        return TEST_ABORTED;
    }

    j = 0;

    /* Generate a uniform range of floats between [-1.0, 1.0] */
    for (i = 0; i < 65537; ++i) {
        src_data[j++] = ((float)i - 32768.0f) / 32768.0f;
    }

    /* Generate floats close to 1.0 */
    const float max_val = 16777216.0f;

    for (i = 0; i < 1024; ++i) {
        float f = (max_val + (float)(512 - i)) / max_val;
        src_data[j++] =  f;
        src_data[j++] = -f;
    }

    for (i = 0; i < 24; ++i) {
        float f = (max_val + (float)(3u << i)) / max_val;
        src_data[j++] =  f;
        src_data[j++] = -f;
    }

    /* Generate floats far outside the [-1.0, 1.0] range */
    for (i = 0; i < 128; ++i) {
        float f = 2.0f + (float) i;
        src_data[j++] =  f;
        src_data[j++] = -f;
    }

    /* Fill the rest with random floats between [-1.0, 1.0] */
    for (i = 0; i < 100000; ++i) {
        src_data[j++] = SDLTest_RandomSint32() / 2147483648.0f;
    }

    /* Shuffle the data for good measure */
    for (i = src_num - 1; i > 0; --i) {
        float f = src_data[i];
        j = SDLTest_RandomIntegerInRange(0, i);
        src_data[i] = src_data[j];
        src_data[j] = f;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        SDL_AudioSpec src_spec, tmp_spec;
        Uint64 convert_begin, convert_end;
        Uint8 *tmp_data, *dst_data;
        int tmp_len, dst_len;
        int ret;

        SDL_zero(src_spec);
        SDL_zero(tmp_spec);

        SDL_AudioFormat format = formats[i];
        const char* format_name = format_names[i];

        /* Formats with > 23 bits can represent every value exactly */
        float min_delta =  1.0f;
        float max_delta = -1.0f;

        /* Subtract 1 bit to account for sign */
        int bits = SDL_AUDIO_BITSIZE(format) - 1;
        float target_max_delta = (bits > 23) ? 0.0f : (1.0f / (float)(1 << bits));
        float target_min_delta = -target_max_delta;

        src_spec.format = SDL_AUDIO_F32;
        src_spec.channels = 1;
        src_spec.freq = 44100;

        tmp_spec.format = format;
        tmp_spec.channels = 1;
        tmp_spec.freq = 44100;

        convert_begin = SDL_GetPerformanceCounter();

        tmp_data = NULL;
        tmp_len = 0;
        ret = SDL_ConvertAudioSamples(&src_spec, (const Uint8*) src_data, src_len, &tmp_spec, &tmp_data, &tmp_len);
        SDLTest_AssertCheck(ret == true, "Expected SDL_ConvertAudioSamples(F32->%s) to succeed", format_name);
        if (!ret) {
            SDL_free(src_data);
            return TEST_ABORTED;
        }

        dst_data = NULL;
        dst_len = 0;
        ret = SDL_ConvertAudioSamples(&tmp_spec, tmp_data, tmp_len, &src_spec, &dst_data, &dst_len);
        SDLTest_AssertCheck(ret == true, "Expected SDL_ConvertAudioSamples(%s->F32) to succeed", format_name);
        if (!ret) {
            SDL_free(tmp_data);
            SDL_free(src_data);
            return TEST_ABORTED;
        }

        convert_end = SDL_GetPerformanceCounter();
        SDLTest_Log("Conversion via %s took %f seconds.", format_name, ((double)(convert_end - convert_begin)) / SDL_GetPerformanceFrequency());

        SDL_free(tmp_data);

        for (j = 0; j < src_num; ++j) {
            float x = src_data[j];
            float y = ((float*)dst_data)[j];
            float d = SDL_clamp(x, -1.0f, 1.0f) - y;

            min_delta = SDL_min(min_delta, d);
            max_delta = SDL_max(max_delta, d);
        }

        SDLTest_AssertCheck(min_delta >= target_min_delta, "%s has min delta of %+f, should be >= %+f", format_name, min_delta, target_min_delta);
        SDLTest_AssertCheck(max_delta <= target_max_delta, "%s has max delta of %+f, should be <= %+f", format_name, max_delta, target_max_delta);

        SDL_free(dst_data);
    }

    SDL_free(src_data);

    return TEST_COMPLETED;
}

/**
 * Check accuracy when switching between formats
 *
 * \sa SDL_SetAudioStreamFormat
 */
static int SDLCALL audio_formatChange(void *arg)
{
    int i;
    SDL_AudioSpec spec1, spec2, spec3;
    int frames_1, frames_2, frames_3;
    int length_1, length_2, length_3;
    int result = 0;
    int status = TEST_ABORTED;
    float* buffer_1 = NULL;
    float* buffer_2 = NULL;
    float* buffer_3 = NULL;
    SDL_AudioStream* stream = NULL;
    double max_error = 0;
    double sum_squared_error = 0;
    double sum_squared_value = 0;
    double signal_to_noise = 0;
    double target_max_error = 0.02;
    double target_signal_to_noise = 75.0;
    int sine_freq = 500;

    SDL_zero(spec1);
    SDL_zero(spec2);
    SDL_zero(spec3);

    spec1.format = SDL_AUDIO_F32;
    spec1.channels = 1;
    spec1.freq = 20000;

    spec2.format = SDL_AUDIO_F32;
    spec2.channels = 1;
    spec2.freq = 40000;

    spec3.format = SDL_AUDIO_F32;
    spec3.channels = 1;
    spec3.freq = 80000;

    frames_1 = spec1.freq;
    frames_2 = spec2.freq;
    frames_3 = spec3.freq * 2;

    length_1 = (int)(frames_1 * sizeof(*buffer_1));
    buffer_1 = (float*) SDL_malloc(length_1);
    if (!SDLTest_AssertCheck(buffer_1 != NULL, "Expected buffer_1 to be created.")) {
        goto cleanup;
    }

    length_2 = (int)(frames_2 * sizeof(*buffer_2));
    buffer_2 = (float*) SDL_malloc(length_2);
    if (!SDLTest_AssertCheck(buffer_2 != NULL, "Expected buffer_2 to be created.")) {
        goto cleanup;
    }

    length_3 = (int)(frames_3 * sizeof(*buffer_3));
    buffer_3 = (float*) SDL_malloc(length_3);
    if (!SDLTest_AssertCheck(buffer_3 != NULL, "Expected buffer_3 to be created.")) {
        goto cleanup;
    }

    for (i = 0; i < frames_1; ++i) {
        buffer_1[i] = (float) sine_wave_sample(i, spec1.freq, sine_freq, 0.0f);
    }

    for (i = 0; i < frames_2; ++i) {
        buffer_2[i] = (float) sine_wave_sample(i, spec2.freq, sine_freq, 0.0f);
    }

    stream = SDL_CreateAudioStream(NULL, NULL);
    if (!SDLTest_AssertCheck(stream != NULL, "Expected SDL_CreateAudioStream to succeed")) {
        goto cleanup;
    }

    result = SDL_SetAudioStreamFormat(stream, &spec1, &spec3);
    if (!SDLTest_AssertCheck(result == true, "Expected SDL_SetAudioStreamFormat(spec1, spec3) to succeed")) {
        goto cleanup;
    }

    result = SDL_GetAudioStreamAvailable(stream);
    if (!SDLTest_AssertCheck(result == 0, "Expected SDL_GetAudioStreamAvailable return 0")) {
        goto cleanup;
    }

    result = SDL_PutAudioStreamData(stream, buffer_1, length_1);
    if (!SDLTest_AssertCheck(result == true, "Expected SDL_PutAudioStreamData(buffer_1) to succeed")) {
        goto cleanup;
    }

    result = SDL_FlushAudioStream(stream);
    if (!SDLTest_AssertCheck(result == true, "Expected SDL_FlushAudioStream to succeed")) {
        goto cleanup;
    }

    result = SDL_SetAudioStreamFormat(stream, &spec2, &spec3);
    if (!SDLTest_AssertCheck(result == true, "Expected SDL_SetAudioStreamFormat(spec2, spec3) to succeed")) {
        goto cleanup;
    }

    result = SDL_PutAudioStreamData(stream, buffer_2, length_2);
    if (!SDLTest_AssertCheck(result == true, "Expected SDL_PutAudioStreamData(buffer_1) to succeed")) {
        goto cleanup;
    }

    result = SDL_FlushAudioStream(stream);
    if (!SDLTest_AssertCheck(result == true, "Expected SDL_FlushAudioStream to succeed")) {
        goto cleanup;
    }

    result = SDL_GetAudioStreamAvailable(stream);
    if (!SDLTest_AssertCheck(result == length_3, "Expected SDL_GetAudioStreamAvailable to return %i, got %i", length_3, result)) {
        goto cleanup;
    }

    result = SDL_GetAudioStreamData(stream, buffer_3, length_3);
    if (!SDLTest_AssertCheck(result == length_3, "Expected SDL_GetAudioStreamData to return %i, got %i", length_3, result)) {
        goto cleanup;
    }

    result = SDL_GetAudioStreamAvailable(stream);
    if (!SDLTest_AssertCheck(result == 0, "Expected SDL_GetAudioStreamAvailable to return 0")) {
        goto cleanup;
    }

    for (i = 0; i < frames_3; ++i) {
        const float output = buffer_3[i];
        const float target = (float) sine_wave_sample(i, spec3.freq, sine_freq, 0.0f);
        const double error = SDL_fabs(target - output);
        max_error = SDL_max(max_error, error);
        sum_squared_error += error * error;
        sum_squared_value += target * target;
    }

    signal_to_noise = 10 * SDL_log10(sum_squared_value / sum_squared_error); /* decibel */
    SDLTest_AssertCheck(test_double_isfinite(sum_squared_value), "Sum of squared target should be finite.");
    SDLTest_AssertCheck(test_double_isfinite(sum_squared_error), "Sum of squared error should be finite.");
    /* Infinity is theoretically possible when there is very little to no noise */
    SDLTest_AssertCheck(!ISNAN(signal_to_noise), "Signal-to-noise ratio should not be NaN.");
    SDLTest_AssertCheck(test_double_isfinite(max_error), "Maximum conversion error should be finite.");
    SDLTest_AssertCheck(signal_to_noise >= target_signal_to_noise, "Conversion signal-to-noise ratio %f dB should be no less than %f dB.",
                        signal_to_noise, target_signal_to_noise);
    SDLTest_AssertCheck(max_error <= target_max_error, "Maximum conversion error %f should be no more than %f.",
                        max_error, target_max_error);

    status = TEST_COMPLETED;

cleanup:
    SDL_free(buffer_1);
    SDL_free(buffer_2);
    SDL_free(buffer_3);
    SDL_DestroyAudioStream(stream);

    return status;
}

/**
 * Check conversions from a sample rate that is far too high, like a broken WAV file can have it
 *
 * \sa SDL_ConvertAudioSamples
 * \sa SDL_GetAudioStreamData
 */
static int SDLCALL audio_resampleHugeRate(void *arg)
{
    const int num_frames = 70000000;
    const SDL_AudioSpec src_spec = { SDL_AUDIO_U8, 1, 2000000000 };
    SDL_AudioSpec dst_spec = { SDL_AUDIO_S16, 8, 48000 };
    const int expected_frames = 1680; /* 70000000 / 2000000000 * 48000 */
    const int expected_len = expected_frames * SDL_AUDIO_FRAMESIZE(dst_spec);
    SDL_AudioStream *stream;
    Uint8 *output = NULL;
    Sint16 frame[8];
    Uint8 *input;
    int output_len = 0;
    bool result;
    int i;

    input = (Uint8 *)SDL_malloc(num_frames);
    if (!input) {
        SDLTest_Log("Skipped: not enough memory");
        return TEST_SKIPPED;
    }
    SDL_memset(input, 0xC0, num_frames / 2); /* 0.5 */
    SDL_memset(input + num_frames / 2, 0x40, num_frames / 2); /* -0.5 */

    result = SDL_ConvertAudioSamples(&src_spec, input, num_frames, &dst_spec, &output, &output_len);
    SDLTest_AssertCheck(result == true, "SDL_ConvertAudioSamples() should succeed: %s", result ? "ok" : SDL_GetError());
    SDLTest_AssertCheck(output_len == expected_len, "The output should have %d bytes, got %d", expected_len, output_len);
    if (output && output_len == expected_len) {
        const Sint16 *samples = (const Sint16 *)output;
        int num_wrong = 0;

        /* skip what is close to the start, the change in the middle and the end */
        for (i = 1; i < expected_frames - 1; ++i) {
            const int expected = (i < expected_frames / 2) ? 16384 : -16384;
            if (i != expected_frames / 2 && SDL_abs(samples[i * 8] - expected) > 16) {
                if (num_wrong++ == 0) {
                    SDLTest_LogError("Frame #%d should be close to %d, got %d", i, expected, samples[i * 8]);
                }
            }
        }
        SDLTest_AssertCheck(num_wrong == 0, "All frames should have the right value, %d are wrong", num_wrong);
    }
    SDL_free(output);

    /* The second frame of this one needs 69 million input frames. SDL can refuse that. */
    dst_spec.freq = 29;
    stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
    SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");
    result = SDL_PutAudioStreamDataNoCopy(stream, input, num_frames, NULL, NULL);
    SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamDataNoCopy() should succeed");
    result = SDL_FlushAudioStream(stream);
    SDLTest_AssertCheck(result == true, "SDL_FlushAudioStream() should succeed");
    for (i = 0; i < 2; ++i) {
        const int len = SDL_GetAudioStreamData(stream, frame, sizeof(frame));
        SDLTest_AssertCheck(len == sizeof(frame) || (i > 0 && len == -1), "Reading frame #%d should return %d bytes%s, got %d",
                            i, (int)sizeof(frame), (i > 0) ? " or fail" : "", len);
    }
    SDL_DestroyAudioStream(stream);

    SDL_free(input);

    return TEST_COMPLETED;
}

/**
 * Check that planar data is refused if its size in bytes doesn't fit an int
 *
 * \sa SDL_PutAudioStreamPlanarData
 */
static int SDLCALL audio_putPlanarDataTooLarge(void *arg)
{
    static const struct
    {
        SDL_AudioFormat format;
        int channels;
        int num_samples;
    } tests[] = {
        { SDL_AUDIO_F32, 1, 0x40000001 }, /* 2^32 + 4 bytes */
        { SDL_AUDIO_F32, 1, 0x20000000 }, /* 2^31 bytes */
        { SDL_AUDIO_S16, 1, 0x40000000 }, /* 2^31 bytes */
        { SDL_AUDIO_F32, 8, 0x08000001 }, /* 2^32 + 32 bytes */
        { SDL_AUDIO_F32, 8, 0x04000000 }, /* 2^31 bytes */
        { SDL_AUDIO_S16, 3, 0x2AAAAAAB }, /* 2^32 + 2 bytes */
        { SDL_AUDIO_U8, 2, 0x7FFFFFFF } /* 2^32 - 2 bytes */
    };
    static const float samples[] = { 0.25f, 0.5f };
    int i;

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const SDL_AudioSpec spec = { tests[i].format, tests[i].channels, 48000 };
        const void *channel_buffers[8] = { NULL };
        SDL_AudioStream *stream;
        int queued;
        bool result;

        /* NULL means silence, so that the test doesn't need gigabytes of samples */
        if (spec.channels == 1) {
            channel_buffers[0] = samples;
        }

        stream = SDL_CreateAudioStream(&spec, &spec);
        SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream(%s, %d channels) should succeed", SDL_GetAudioFormatName(spec.format), spec.channels);

        result = SDL_PutAudioStreamPlanarData(stream, channel_buffers, spec.channels, 2);
        SDLTest_AssertCheck(result == true, "Putting 2 samples should succeed");
        queued = SDL_GetAudioStreamQueued(stream);
        SDLTest_AssertCheck(queued == 2 * SDL_AUDIO_FRAMESIZE(spec), "The stream should have %d bytes, got %d", (int)(2 * SDL_AUDIO_FRAMESIZE(spec)), queued);
        SDL_ClearAudioStream(stream);

        result = SDL_PutAudioStreamPlanarData(stream, channel_buffers, spec.channels, tests[i].num_samples);
        SDLTest_AssertCheck(result == false, "Putting %d samples should fail", tests[i].num_samples);
        queued = SDL_GetAudioStreamQueued(stream);
        SDLTest_AssertCheck(queued == 0, "The stream should still be empty, got %d bytes", queued);

        SDL_DestroyAudioStream(stream);
    }

    return TEST_COMPLETED;
}

typedef struct
{
    SDL_AudioStream *stream;
    SDL_AudioSpec output_spec;
    int num_calls;
} audio_FormatChanger;

/* The input of the tests below is mono S16 with this value. */
#define AUDIO_CHANGER_SAMPLE 8192

static void audio_changeOutputFormat(audio_FormatChanger *changer)
{
    if (changer->num_calls++ == 0) {
        const bool result = SDL_SetAudioStreamFormat(changer->stream, NULL, &changer->output_spec);
        SDLTest_AssertCheck(result == true, "Changing the output format in the callback should succeed");
    }
}

static void SDLCALL audio_changeFormatOnGet(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    audio_changeOutputFormat((audio_FormatChanger *)userdata);
}

static void SDLCALL audio_changeFormatOnComplete(void *userdata, const void *buf, int len)
{
    audio_changeOutputFormat((audio_FormatChanger *)userdata);
}

/**
 * Reads from a stream while a callback changes its output format. The data starts in the old format, and goes
 * on in the new one after the first `old_frames` frames.
 */
static void audio_readWhileFormatChanges(audio_FormatChanger *changer, const SDL_AudioSpec *old_spec, int old_frames, int len)
{
    static float buffer[2048];
    Uint8 *output = (Uint8 *)buffer;
    const int old_len = old_frames * SDL_AUDIO_FRAMESIZE(*old_spec);
    const int new_framesize = SDL_AUDIO_FRAMESIZE(changer->output_spec);
    const int expected_len = old_len + (len - old_len) / new_framesize * new_framesize;
    int num_wrong = 0;
    int pos = 0;
    int result;
    int i;

    SDLTest_AssertCheck(len < (int)sizeof(buffer), "The test should use a large enough buffer");
    SDL_memset(output, 0xEE, sizeof(buffer));
    result = SDL_GetAudioStreamData(changer->stream, output, len);
    SDLTest_AssertCheck(changer->num_calls > 0, "The callback should run");
    SDLTest_AssertCheck(result == expected_len, "Asked for %d bytes, SDL_GetAudioStreamData() should return %d, got %d", len, expected_len, result);

    while (pos < expected_len) {
        const SDL_AudioSpec *spec = (pos < old_len) ? old_spec : &changer->output_spec;
        bool ok;
        if (spec->format == SDL_AUDIO_F32) {
            float value;
            SDL_memcpy(&value, output + pos, sizeof(value));
            ok = (SDL_fabsf(value - AUDIO_CHANGER_SAMPLE / 32768.0f) < 0.0001f);
        } else {
            Sint16 value;
            SDL_memcpy(&value, output + pos, sizeof(value));
            ok = (SDL_abs(value - AUDIO_CHANGER_SAMPLE) <= 1);
        }
        if (!ok && num_wrong++ == 0) {
            SDLTest_LogError("The sample at offset %d is wrong", pos);
        }
        pos += SDL_AUDIO_BYTESIZE(spec->format);
    }
    SDLTest_AssertCheck(num_wrong == 0, "All samples should have the right value and format, %d are wrong", num_wrong);

    for (i = (int)sizeof(buffer); i > len && output[i - 1] == 0xEE; --i) {
    }
    SDLTest_AssertCheck(i == len, "Nothing should be written after %d bytes, but data goes up to %d", len, i);
}

/**
 * Check that reading from a stream respects the size of the buffer if a callback changes the output format
 *
 * \sa SDL_GetAudioStreamData
 * \sa SDL_SetAudioStreamGetCallback
 * \sa SDL_PutAudioStreamDataNoCopy
 */
static int SDLCALL audio_changeFormatInCallback(void *arg)
{
    static const struct
    {
        SDL_AudioSpec before;
        SDL_AudioSpec after;
        int len;
    } tests[] = {
        { { SDL_AUDIO_S16, 1, 48000 }, { SDL_AUDIO_F32, 2, 48000 }, 1024 }, /* larger frames */
        { { SDL_AUDIO_S16, 1, 48000 }, { SDL_AUDIO_F32, 2, 48000 }, 1022 }, /* not a multiple of the new size */
        { { SDL_AUDIO_F32, 2, 48000 }, { SDL_AUDIO_S16, 1, 48000 }, 1024 }, /* smaller frames */
        { { SDL_AUDIO_S16, 1, 48000 }, { SDL_AUDIO_F32, 2, 48000 }, 4 } /* less than a frame in the new format */
    };
    const SDL_AudioSpec input_spec = { SDL_AUDIO_S16, 1, 48000 };
    Sint16 input[2048];
    int i;

    for (i = 0; i < SDL_arraysize(input); ++i) {
        input[i] = AUDIO_CHANGER_SAMPLE;
    }

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        audio_FormatChanger changer;
        bool result;

        SDLTest_Log("Change from %s, %d channels to %s, %d channels in a get callback", SDL_GetAudioFormatName(tests[i].before.format),
                    tests[i].before.channels, SDL_GetAudioFormatName(tests[i].after.format), tests[i].after.channels);
        changer.stream = SDL_CreateAudioStream(&input_spec, &tests[i].before);
        SDLTest_AssertCheck(changer.stream != NULL, "SDL_CreateAudioStream() should succeed");
        changer.output_spec = tests[i].after;
        changer.num_calls = 0;
        SDL_SetAudioStreamGetCallback(changer.stream, audio_changeFormatOnGet, &changer);
        result = SDL_PutAudioStreamData(changer.stream, input, sizeof(input));
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamData() should succeed");
        audio_readWhileFormatChanges(&changer, &tests[i].before, 0, tests[i].len);
        SDL_DestroyAudioStream(changer.stream);
    }

    /* The callback for the first buffer is called when all of it was read. Without a flush after it, the stream
       takes the data from both buffers at once, so all of it is in the old format. */
    for (i = 0; i < 2 * (SDL_arraysize(tests) - 1); ++i) {
        const bool flush = (i % 2) == 0;
        const int first_frames = 100;
        const SDL_AudioSpec *before = &tests[i / 2].before;
        const SDL_AudioSpec *after = &tests[i / 2].after;
        const int len = tests[i / 2].len;
        audio_FormatChanger changer;
        bool result;

        SDLTest_Log("Change from %s, %d channels to %s, %d channels in a completion callback, %s flush", SDL_GetAudioFormatName(before->format),
                    before->channels, SDL_GetAudioFormatName(after->format), after->channels, flush ? "with" : "without");
        changer.stream = SDL_CreateAudioStream(&input_spec, before);
        SDLTest_AssertCheck(changer.stream != NULL, "SDL_CreateAudioStream() should succeed");
        changer.output_spec = *after;
        changer.num_calls = 0;
        result = SDL_PutAudioStreamDataNoCopy(changer.stream, input, first_frames * sizeof(*input), audio_changeFormatOnComplete, &changer);
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamDataNoCopy() should succeed");
        if (flush) {
            result = SDL_FlushAudioStream(changer.stream);
            SDLTest_AssertCheck(result == true, "SDL_FlushAudioStream() should succeed");
        }
        result = SDL_PutAudioStreamData(changer.stream, input, sizeof(input));
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamData() should succeed");
        audio_readWhileFormatChanges(&changer, before, flush ? first_frames : (len / SDL_AUDIO_FRAMESIZE(*before)), len);
        SDL_DestroyAudioStream(changer.stream);
    }

    return TEST_COMPLETED;
}

/**
 * Check streams that use the same channel map for the input and the output
 *
 * \sa SDL_SetAudioStreamInputChannelMap
 * \sa SDL_SetAudioStreamOutputChannelMap
 */
static int SDLCALL audio_sameChannelMapOnBothEnds(void *arg)
{
    static const struct
    {
        int channels;
        int map[4];
    } maps[] = {
        { 2, { 1, 0 } },
        { 2, { 1, 1 } },
        { 2, { 0, -1 } },
        { 2, { -1, -1 } },
        { 3, { 1, 2, 0 } },
        { 3, { 0, 2, 1 } },
        { 3, { -1, 0, 1 } },
        { 4, { 3, 2, 1, 0 } },
        { 4, { 1, 0, 2, 2 } },
        { 4, { 1, 0, 3, -1 } }
    };
    static const struct
    {
        SDL_AudioFormat input_format;
        SDL_AudioFormat output_format;
        int output_freq;
        float gain;
    } conversions[] = {
        { SDL_AUDIO_S16, SDL_AUDIO_S16, 48000, 1.0f },
        { SDL_AUDIO_S16, SDL_AUDIO_S16, 48000, 0.5f },
        { SDL_AUDIO_S16, SDL_AUDIO_S16, 24000, 1.0f },
        { SDL_AUDIO_S16LE, SDL_AUDIO_S16BE, 48000, 1.0f },
        { SDL_AUDIO_S16, SDL_AUDIO_F32, 48000, 1.0f }
    };
    enum { INPUT_FRAMES = 200 };
    int i, j, ch, frame;

    for (i = 0; i < SDL_arraysize(maps); ++i) {
        const int channels = maps[i].channels;
        const int *map = maps[i].map;

        for (j = 0; j < SDL_arraysize(conversions); ++j) {
            const SDL_AudioSpec input_spec = { conversions[j].input_format, channels, 48000 };
            const SDL_AudioSpec output_spec = { conversions[j].output_format, channels, conversions[j].output_freq };
            const SDL_AudioSpec float_spec = { SDL_AUDIO_F32, channels, conversions[j].output_freq };
            const int output_frames = INPUT_FRAMES / (48000 / output_spec.freq);
            const int output_len = output_frames * SDL_AUDIO_FRAMESIZE(output_spec);
            Sint16 input[INPUT_FRAMES * 4];
            float output[INPUT_FRAMES * 4];
            Uint8 *floats = NULL;
            int floats_len = 0;
            SDL_AudioStream *stream;
            bool result;
            int len;

            for (frame = 0; frame < INPUT_FRAMES; ++frame) {
                for (ch = 0; ch < channels; ++ch) {
                    const Sint16 sample = (Sint16)((ch + 1) * 4096);
                    input[frame * channels + ch] = (input_spec.format == SDL_AUDIO_S16LE) ? SDL_Swap16LE(sample) : SDL_Swap16BE(sample);
                }
            }

            stream = SDL_CreateAudioStream(&input_spec, &output_spec);
            SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");
            result = SDL_SetAudioStreamGain(stream, conversions[j].gain);
            SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamGain() should succeed");
            result = SDL_SetAudioStreamInputChannelMap(stream, map, channels);
            SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamInputChannelMap() should succeed");
            result = SDL_SetAudioStreamOutputChannelMap(stream, map, channels);
            SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamOutputChannelMap() should succeed");
            result = SDL_PutAudioStreamData(stream, input, INPUT_FRAMES * SDL_AUDIO_FRAMESIZE(input_spec));
            SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamData() should succeed");
            result = SDL_FlushAudioStream(stream);
            SDLTest_AssertCheck(result == true, "SDL_FlushAudioStream() should succeed");
            len = SDL_GetAudioStreamData(stream, output, sizeof(output));
            SDLTest_AssertCheck(len == output_len, "SDL_GetAudioStreamData() should return %d bytes, got %d", output_len, len);
            SDL_DestroyAudioStream(stream);

            result = SDL_ConvertAudioSamples(&output_spec, (const Uint8 *)output, output_len, &float_spec, &floats, &floats_len);
            SDLTest_AssertCheck(result == true, "SDL_ConvertAudioSamples() should succeed");
            if (floats && floats_len == output_frames * SDL_AUDIO_FRAMESIZE(float_spec)) {
                const float *samples = (const float *)floats + (output_frames / 2) * channels;

                for (ch = 0; ch < channels; ++ch) {
                    /* the input map says where each channel comes from, then the output map does it again */
                    const int source = (map[ch] == -1) ? -1 : map[map[ch]];
                    const float expected = (source + 1) * 0.125f * conversions[j].gain;
                    SDLTest_AssertCheck(SDL_fabsf(samples[ch] - expected) < 0.001f, "Map #%d, conversion #%d: channel %d should be %f, got %f",
                                        i, j, ch, expected, samples[ch]);
                }
            }
            SDL_free(floats);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Check that channels without planar data are filled with silence, no matter how many channels there are
 *
 * \sa SDL_PutAudioStreamPlanarData
 */
static int SDLCALL audio_putPlanarDataSilence(void *arg)
{
    enum { NUM_SAMPLES = 4 };
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_U8, SDL_AUDIO_S8, SDL_AUDIO_S16, SDL_AUDIO_F32 };
    static const struct
    {
        bool have_array;
        int num_channels; /* 1 stands for the number of channels that the stream has */
        bool silent;
    } tests[] = {
        { true, 1, false },
        { true, -1, false },
        { true, 100, false },
        { true, 0, true },
        { false, 1, true },
        { false, -1, true },
        { false, 0, true }
    };
    float data[NUM_SAMPLES];
    int channels, i, j, k;

    SDL_memset(data, 0x3E, sizeof(data));

    for (channels = 1; channels <= 2; ++channels) {
        for (i = 0; i < SDL_arraysize(formats); ++i) {
            const SDL_AudioSpec spec = { formats[i], channels, 48000 };
            const int len = NUM_SAMPLES * SDL_AUDIO_FRAMESIZE(spec);

            for (j = 0; j < SDL_arraysize(tests); ++j) {
                const Uint8 expected = tests[j].silent ? (Uint8)SDL_GetSilenceValueForFormat(spec.format) : 0x3E;
                const void *channel_buffers[2];
                Uint8 output[sizeof(data) * 2];
                SDL_AudioStream *stream;
                int num_wrong = 0;
                int result_len;
                bool result;

                channel_buffers[0] = channel_buffers[1] = tests[j].have_array ? data : NULL;

                stream = SDL_CreateAudioStream(&spec, &spec);
                SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");
                result = SDL_PutAudioStreamPlanarData(stream, channel_buffers, (tests[j].num_channels == 1) ? channels : tests[j].num_channels, NUM_SAMPLES);
                SDLTest_AssertCheck(result == true, "Putting %s with %d channels and num_channels %d should succeed: %s", tests[j].have_array ? "data" : "NULL",
                                    channels, tests[j].num_channels, result ? "ok" : SDL_GetError());
                SDL_zeroa(output);
                result_len = SDL_GetAudioStreamData(stream, output, sizeof(output));
                SDLTest_AssertCheck(result_len == len, "The stream should have %d bytes, got %d", len, result_len);
                for (k = 0; k < len; ++k) {
                    num_wrong += (output[k] != expected);
                }
                SDLTest_AssertCheck(num_wrong == 0, "The stream should have %s, %d bytes are wrong", tests[j].silent ? "silence" : "the data", num_wrong);
                SDL_DestroyAudioStream(stream);
            }
        }
    }

    return TEST_COMPLETED;
}

/* Counts how many allocations the current thread has made and not freed yet. */
static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_ThreadID thread;
    int count;
} audio_allocations;

static void audio_countAllocation(const void *old_mem, const void *new_mem)
{
    if (SDL_GetCurrentThreadID() == audio_allocations.thread) {
        audio_allocations.count += (new_mem != NULL);
        audio_allocations.count -= (old_mem != NULL);
    }
}

static void *SDLCALL audio_countingMalloc(size_t size)
{
    void *mem = audio_allocations.malloc_func(size);
    audio_countAllocation(NULL, mem);
    return mem;
}

static void *SDLCALL audio_countingCalloc(size_t nmemb, size_t size)
{
    void *mem = audio_allocations.calloc_func(nmemb, size);
    audio_countAllocation(NULL, mem);
    return mem;
}

static void *SDLCALL audio_countingRealloc(void *mem, size_t size)
{
    void *new_mem = audio_allocations.realloc_func(mem, size);
    if (new_mem) {
        audio_countAllocation(mem, new_mem);
    }
    return new_mem;
}

static void SDLCALL audio_countingFree(void *mem)
{
    audio_countAllocation(mem, NULL);
    audio_allocations.free_func(mem);
}

static void audio_startCountingAllocations(void)
{
    SDL_GetMemoryFunctions(&audio_allocations.malloc_func, &audio_allocations.calloc_func, &audio_allocations.realloc_func, &audio_allocations.free_func);
    audio_allocations.thread = SDL_GetCurrentThreadID();
    audio_allocations.count = 0;
    SDL_SetMemoryFunctions(audio_countingMalloc, audio_countingCalloc, audio_countingRealloc, audio_countingFree);
}

static int audio_stopCountingAllocations(void)
{
    SDL_SetMemoryFunctions(audio_allocations.malloc_func, audio_allocations.calloc_func, audio_allocations.realloc_func, audio_allocations.free_func);
    return audio_allocations.count;
}

/**
 * Check that planar data isn't leaked if there is no memory to add it to the stream
 *
 * \sa SDL_PutAudioStreamPlanarData
 */
static int SDLCALL audio_putPlanarDataOutOfMemory(void *arg)
{
    enum { NUM_SAMPLES = 1000 };
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    const int len = NUM_SAMPLES * SDL_AUDIO_FRAMESIZE(spec);
    static const Sint16 samples[NUM_SAMPLES] = { 0 };
    const void *channel_buffers[] = { samples, samples };
    SDL_AudioStream *stream;
    int num_puts = 0;
    int num_leaks;
    int queued;
    bool failed;
    bool result;

    stream = SDL_CreateAudioStream(&spec, &spec);
    SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");

    /* The first allocation is for the samples. There is some spare memory in the stream, so the second one isn't needed right away. */
    for (;;) {
        audio_startCountingAllocations();
        FailAllocation(1);
        result = SDL_PutAudioStreamPlanarData(stream, channel_buffers, 2, NUM_SAMPLES);
        failed = RestoreAllocations();
        num_leaks = audio_stopCountingAllocations();
        if (!result || failed) {
            break;
        }
        if (++num_puts == 100) {
            break;
        }
    }
    SDLTest_AssertCheck(failed == true, "Putting data should need a second allocation");
    SDLTest_AssertCheck(result == false, "Putting data should fail without memory");
    SDLTest_AssertCheck(num_leaks == 0, "Putting data shouldn't leak when it fails, %d allocations are left", num_leaks);

    queued = SDL_GetAudioStreamQueued(stream);
    SDLTest_AssertCheck(queued == num_puts * len, "The stream should have %d bytes, got %d", num_puts * len, queued);
    result = SDL_PutAudioStreamPlanarData(stream, channel_buffers, 2, NUM_SAMPLES);
    SDLTest_AssertCheck(result == true, "Putting data should succeed when there is memory again");
    queued = SDL_GetAudioStreamQueued(stream);
    SDLTest_AssertCheck(queued == (num_puts + 1) * len, "The stream should have %d bytes, got %d", (num_puts + 1) * len, queued);

    SDL_DestroyAudioStream(stream);

    return TEST_COMPLETED;
}

/**
 * Check how much data comes out of streams with a frequency ratio
 *
 * \sa SDL_SetAudioStreamFrequencyRatio
 */
static int SDLCALL audio_frequencyRatioLength(void *arg)
{
    static const struct
    {
        int input_freq;
        int output_freq;
        float ratio;
        int input_frames;
        int expected; /* input_frames * output_freq / (input_freq * ratio), rounded up */
        int tolerance;
    } tests[] = {
        { 48000, 48000, 0.5f, 1000, 2000, 0 },
        { 48000, 44100, 2.0f, 1000, 460, 0 },
        { 48000, 36000, 0.5f, 2000, 3000, 0 },
        { 44100, 30870, 0.7f, 1000, 1000, 1 },
        { 100, 100, 0.01f, 100, 10000, 1 },
        { 99, 100, 0.01f, 100, 10102, 1 }, /* less than 1 Hz */
        { 50, 100, 0.01f, 100, 20000, 1 },
        { 48000, 48000, 1.00001f, 1000000, 999990, 1 }, /* less than 1 Hz of difference */
        { 48000, 48000, 0.99999f, 1000000, 1000011, 1 },
        { 2000000000, 48000, 100.0f, 1000000, 1, 0 }, /* 200 GHz */
        { 2000000000, 29, 100.0f, 1000000, 1, 0 },
        { SDL_MAX_SINT32, SDL_MAX_SINT32, 1.0f, 1000, 1000, 0 }
    };
    const int max_input_frames = 1000000;
    Uint8 *input;
    int i;

    input = (Uint8 *)SDL_malloc(max_input_frames);
    SDLTest_AssertCheck(input != NULL, "Allocating the input should succeed");
    if (!input) {
        return TEST_ABORTED;
    }
    SDL_memset(input, 0x80, max_input_frames);

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const SDL_AudioSpec input_spec = { SDL_AUDIO_U8, 1, tests[i].input_freq };
        const SDL_AudioSpec output_spec = { SDL_AUDIO_U8, 1, tests[i].output_freq };
        SDL_AudioStream *stream;
        Uint8 output[4096];
        int available, len;
        int total = 0;
        bool result;

        SDLTest_Log("%d frames from %d Hz to %d Hz with a ratio of %f", tests[i].input_frames, tests[i].input_freq, tests[i].output_freq, tests[i].ratio);
        stream = SDL_CreateAudioStream(&input_spec, &output_spec);
        SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");
        result = SDL_SetAudioStreamFrequencyRatio(stream, tests[i].ratio);
        SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamFrequencyRatio() should succeed");
        result = SDL_PutAudioStreamData(stream, input, tests[i].input_frames);
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamData() should succeed");
        result = SDL_FlushAudioStream(stream);
        SDLTest_AssertCheck(result == true, "SDL_FlushAudioStream() should succeed");

        available = SDL_GetAudioStreamAvailable(stream);
        SDLTest_AssertCheck(SDL_abs(available - tests[i].expected) <= tests[i].tolerance, "The stream should have %d frames (+/- %d), got %d",
                            tests[i].expected, tests[i].tolerance, available);
        do {
            len = SDL_GetAudioStreamData(stream, output, sizeof(output));
            total += len;
        } while (len > 0 && total < 2 * tests[i].expected);
        SDLTest_AssertCheck(len == 0 && total == available, "Reading everything should return %d frames, got %d", available, total);

        SDL_DestroyAudioStream(stream);
    }

    SDL_free(input);

    return TEST_COMPLETED;
}

/**
 * Check which frequency ratios and gains a stream accepts
 *
 * \sa SDL_SetAudioStreamFrequencyRatio
 * \sa SDL_SetAudioStreamGain
 */
static int SDLCALL audio_invalidRatioAndGain(void *arg)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 1, 48000 };
    const union
    {
        Uint32 bits;
        float value;
    } positive_nan = { 0x7FC00000 }, negative_nan = { 0xFFC00000 }, infinity = { 0x7F800000 };
    const struct
    {
        float value;
        bool valid_ratio;
        bool valid_gain;
    } tests[] = {
        { 0.01f, true, true },
        { 100.0f, true, true },
        { 0.0f, false, true },
        { 0.009f, false, true },
        { 100.1f, false, true },
        { -1.0f, false, false },
        { positive_nan.value, false, false },
        { negative_nan.value, false, false }
    };
    SDL_AudioStream *stream;
    float value;
    bool result;
    int i;

    stream = SDL_CreateAudioStream(&spec, &spec);
    SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        SDL_SetAudioStreamFrequencyRatio(stream, 1.0f);
        result = SDL_SetAudioStreamFrequencyRatio(stream, tests[i].value);
        SDLTest_AssertCheck(result == tests[i].valid_ratio, "SDL_SetAudioStreamFrequencyRatio(%f) should %s", tests[i].value, tests[i].valid_ratio ? "succeed" : "fail");
        value = SDL_GetAudioStreamFrequencyRatio(stream);
        SDLTest_AssertCheck(value == (tests[i].valid_ratio ? tests[i].value : 1.0f), "SDL_GetAudioStreamFrequencyRatio() should return %f, got %f",
                            tests[i].valid_ratio ? tests[i].value : 1.0f, value);

        SDL_SetAudioStreamGain(stream, 1.0f);
        result = SDL_SetAudioStreamGain(stream, tests[i].value);
        SDLTest_AssertCheck(result == tests[i].valid_gain, "SDL_SetAudioStreamGain(%f) should %s", tests[i].value, tests[i].valid_gain ? "succeed" : "fail");
        value = SDL_GetAudioStreamGain(stream);
        SDLTest_AssertCheck(value == (tests[i].valid_gain ? tests[i].value : 1.0f), "SDL_GetAudioStreamGain() should return %f, got %f",
                            tests[i].valid_gain ? tests[i].value : 1.0f, value);
    }

    result = SDL_SetAudioStreamFrequencyRatio(stream, infinity.value);
    SDLTest_AssertCheck(result == false, "SDL_SetAudioStreamFrequencyRatio() should fail with infinity");

    SDL_DestroyAudioStream(stream);

    return TEST_COMPLETED;
}

typedef struct
{
    int num_calls;
    int additional_amount;
    int total_amount;
} audio_GetRequest;

static void audio_putSilence(SDL_AudioStream *stream, int len)
{
    static const float silence[2048] = { 0.0f };

    while (len > 0) {
        const int size = SDL_min(len, (int)sizeof(silence));
        if (!SDL_PutAudioStreamData(stream, silence, size)) {
            SDLTest_LogError("SDL_PutAudioStreamData() failed: %s", SDL_GetError());
            break;
        }
        len -= size;
    }
}

static void SDLCALL audio_putAdditionalAmount(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    audio_GetRequest *request = (audio_GetRequest *)userdata;

    ++request->num_calls;
    request->additional_amount = additional_amount;
    request->total_amount = total_amount;
    audio_putSilence(stream, additional_amount);
}

/**
 * Check that a get callback which supplies what it is asked for always satisfies the request
 *
 * \sa SDL_SetAudioStreamGetCallback
 */
static int SDLCALL audio_getCallbackAdditionalAmount(void *arg)
{
    enum { READ_MORE, FLUSH, CHANGE_FORMAT, CLEAR, PUT_ENOUGH };
    static const struct
    {
        int action;
        const char *name;
    } steps[] = {
        { READ_MORE, "the start" },
        { READ_MORE, "reading" },
        { READ_MORE, "reading" },
        { FLUSH, "a flush" },
        { READ_MORE, "reading" },
        { CHANGE_FORMAT, "a format change" },
        { READ_MORE, "reading" },
        { CLEAR, "clearing the stream" },
        { READ_MORE, "reading" },
        { PUT_ENOUGH, "putting enough data" }
    };
    static const int freqs[] = { 8000, 11025, 44100, 48000, 96000, 192000 };
    enum { REQUEST_FRAMES = 1024 };
    int i, j, k;

    for (i = 0; i < SDL_arraysize(freqs); ++i) {
        for (j = 0; j < SDL_arraysize(freqs); ++j) {
            const SDL_AudioSpec output_spec = { SDL_AUDIO_S16, 1, freqs[j] };
            const int len = REQUEST_FRAMES * SDL_AUDIO_FRAMESIZE(output_spec);
            SDL_AudioSpec input_spec = { SDL_AUDIO_F32, 1, freqs[i] };
            Sint16 output[REQUEST_FRAMES];
            audio_GetRequest request;
            SDL_AudioStream *stream;
            bool result;

            SDLTest_Log("Resample from %d Hz to %d Hz", freqs[i], freqs[j]);
            stream = SDL_CreateAudioStream(&input_spec, &output_spec);
            SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");
            result = SDL_SetAudioStreamGetCallback(stream, audio_putAdditionalAmount, &request);
            SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamGetCallback() should succeed");

            for (k = 0; k < SDL_arraysize(steps); ++k) {
                int max_total, got;

                if (steps[k].action == FLUSH) {
                    SDL_FlushAudioStream(stream);
                } else if (steps[k].action == CHANGE_FORMAT) {
                    input_spec.channels = 2;
                    input_spec.freq = freqs[(i + 1) % SDL_arraysize(freqs)];
                    result = SDL_SetAudioStreamFormat(stream, &input_spec, NULL);
                    SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamFormat() should succeed");
                } else if (steps[k].action == CLEAR) {
                    SDL_ClearAudioStream(stream);
                }

                /* the resampler also looks at a few frames after the last one that it needs */
                max_total = (int)(((Sint64)REQUEST_FRAMES * input_spec.freq) / output_spec.freq + 20) * SDL_AUDIO_FRAMESIZE(input_spec);
                if (steps[k].action == PUT_ENOUGH) {
                    audio_putSilence(stream, max_total);
                    SDL_FlushAudioStream(stream);
                }

                SDL_zero(request);
                got = SDL_GetAudioStreamData(stream, output, len);
                SDLTest_AssertCheck(request.num_calls == 1, "The callback should be called once, got %d", request.num_calls);
                SDLTest_AssertCheck(got == len, "After %s, the stream should deliver %d bytes, got %d", steps[k].name, len, got);
                SDLTest_AssertCheck(request.additional_amount <= request.total_amount && request.total_amount <= max_total,
                                    "The callback should be asked for up to %d bytes, got %d additional and %d total", max_total, request.additional_amount, request.total_amount);
                if (steps[k].action == PUT_ENOUGH) {
                    SDLTest_AssertCheck(request.additional_amount == 0, "No additional data should be needed, got %d bytes", request.additional_amount);
                }
            }

            SDL_DestroyAudioStream(stream);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Check that nothing is leaked if there isn't enough memory to create a stream
 *
 * \sa SDL_CreateAudioStream
 */
static int SDLCALL audio_createStreamOutOfMemory(void *arg)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    int i;

    SDL_SetError("Allocate the error buffer of this thread");
    SDL_ClearError();

    for (i = 0; i < 100; ++i) {
        SDL_AudioStream *stream;
        int num_leaks;
        bool failed;

        audio_startCountingAllocations();
        FailAllocation(i);
        stream = SDL_CreateAudioStream(&spec, &spec);
        failed = RestoreAllocations();
        num_leaks = audio_stopCountingAllocations();

        if (!failed) {
            SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed with enough memory");
            SDL_DestroyAudioStream(stream);
            break;
        }
        SDLTest_AssertCheck(stream == NULL, "SDL_CreateAudioStream() should fail if allocation #%d fails", i);
        SDLTest_AssertCheck(num_leaks == 0, "Nothing should be leaked if allocation #%d fails, %d allocations are left", i, num_leaks);
        SDL_DestroyAudioStream(stream);
    }
    SDLTest_AssertCheck(i > 0 && i < 100, "SDL_CreateAudioStream() should need some allocations, got %d", i);

    return TEST_COMPLETED;
}

typedef struct
{
    SDL_AudioStream *stream;
    bool copy;
    int num_puts;
    int num_completed;
    SDL_AudioSpec spec;
} audio_BufferLoop;

static void SDLCALL audio_putBufferForever(void *userdata, const void *buf, int len)
{
    audio_BufferLoop *loop = (audio_BufferLoop *)userdata;
    bool result;

    SDL_GetAudioStreamFormat(loop->stream, &loop->spec, NULL);
    ++loop->num_completed;
    if (loop->num_completed < 10) {
        if (loop->copy) {
            SDL_PutAudioStreamData(loop->stream, buf, len);
        } else {
            result = SDL_PutAudioStreamDataNoCopy(loop->stream, buf, len, audio_putBufferForever, loop);
            loop->num_puts += result;
        }
    }
}

/**
 * Check destroying a stream with a completion callback that always adds more data
 *
 * \sa SDL_DestroyAudioStream
 * \sa SDL_PutAudioStreamDataNoCopy
 */
static int SDLCALL audio_putWhileDestroying(void *arg)
{
    static const Sint16 samples[200] = { 0 };
    static const int swapped[] = { 1, 0 };
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    int i;

    SDL_SetError("Allocate the error buffer of this thread");
    SDL_ClearError();

    for (i = 0; i < 2; ++i) {
        audio_BufferLoop loop;
        int num_leaks;
        bool result;

        SDL_zero(loop);
        loop.copy = (i == 1);

        audio_startCountingAllocations();
        loop.stream = SDL_CreateAudioStream(&spec, &spec);
        result = SDL_SetAudioStreamInputChannelMap(loop.stream, swapped, SDL_arraysize(swapped));
        loop.num_puts += SDL_PutAudioStreamDataNoCopy(loop.stream, samples, sizeof(samples), audio_putBufferForever, &loop);
        SDL_DestroyAudioStream(loop.stream);
        num_leaks = audio_stopCountingAllocations();

        SDLTest_AssertCheck(loop.stream != NULL, "SDL_CreateAudioStream() should succeed");
        SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamInputChannelMap() should succeed");
        SDLTest_AssertCheck(loop.num_puts > 0, "SDL_PutAudioStreamDataNoCopy() should succeed");
        SDLTest_AssertCheck(loop.num_completed == loop.num_puts, "The stream took %d buffers, so it should give back as many, got %d", loop.num_puts, loop.num_completed);
        SDLTest_AssertCheck(loop.spec.format == spec.format && loop.spec.channels == spec.channels && loop.spec.freq == spec.freq, "The callback should still get the format of the stream");
        SDLTest_AssertCheck(num_leaks == 0, "Nothing should be leaked if the callback puts %s, %d allocations are left", loop.copy ? "a copy" : "its buffer", num_leaks);
    }

    return TEST_COMPLETED;
}

/**
 * Check that streams can be read to any address
 *
 * \sa SDL_GetAudioStreamData
 */
static int SDLCALL audio_readToUnalignedBuffer(void *arg)
{
    static const struct
    {
        const char *name;
        SDL_AudioSpec input;
        SDL_AudioSpec output;
        float gain;
        bool swap; /* swap the channels of the output */
    } tests[] = {
        { "copy", { SDL_AUDIO_F32, 2, 48000 }, { SDL_AUDIO_F32, 2, 48000 }, 1.0f, false },
        { "gain", { SDL_AUDIO_F32, 2, 48000 }, { SDL_AUDIO_F32, 2, 48000 }, 0.5f, false },
        { "channel map", { SDL_AUDIO_F32, 2, 48000 }, { SDL_AUDIO_F32, 2, 48000 }, 1.0f, true },
        { "16-bit channel map", { SDL_AUDIO_S16, 2, 48000 }, { SDL_AUDIO_S16, 2, 48000 }, 1.0f, true },
        { "mono to stereo", { SDL_AUDIO_F32, 1, 48000 }, { SDL_AUDIO_F32, 2, 48000 }, 1.0f, false },
        { "5.1 to stereo", { SDL_AUDIO_F32, 6, 48000 }, { SDL_AUDIO_F32, 2, 48000 }, 1.0f, false },
        { "resample", { SDL_AUDIO_F32, 2, 44100 }, { SDL_AUDIO_F32, 2, 48000 }, 1.0f, false }
    };
    static const int swapped[] = { 1, 0 };
    enum { INPUT_SAMPLES = 4800, MAX_OUTPUT = 40000 };
    Sint16 *input16;
    float *input32;
    Uint8 *expected, *output;
    int i, offset;

    input16 = (Sint16 *)SDL_malloc(INPUT_SAMPLES * sizeof(*input16));
    input32 = (float *)SDL_malloc(INPUT_SAMPLES * sizeof(*input32));
    expected = (Uint8 *)SDL_malloc(MAX_OUTPUT);
    output = (Uint8 *)SDL_malloc(MAX_OUTPUT);
    SDLTest_AssertCheck(input16 && input32 && expected && output, "Allocating the buffers should succeed");
    for (i = 0; i < INPUT_SAMPLES; ++i) {
        input16[i] = (Sint16)((i * 73) % 20000 - 10000);
        input32[i] = input16[i] / 32768.0f;
    }

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const int sample_size = SDL_AUDIO_BYTESIZE(tests[i].output.format);
        const int input_len = INPUT_SAMPLES * SDL_AUDIO_BYTESIZE(tests[i].input.format);
        int expected_len = 0;

        SDLTest_Log("Test: %s", tests[i].name);

        /* the first pass is for an aligned buffer */
        for (offset = 0; offset < sample_size; ++offset) {
            Uint8 *dst = (offset == 0) ? expected : output;
            SDL_AudioStream *stream;
            bool result;
            int len;

            stream = SDL_CreateAudioStream(&tests[i].input, &tests[i].output);
            SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");
            SDL_SetAudioStreamGain(stream, tests[i].gain);
            if (tests[i].swap) {
                SDL_SetAudioStreamOutputChannelMap(stream, swapped, SDL_arraysize(swapped));
            }
            result = SDL_PutAudioStreamData(stream, (tests[i].input.format == SDL_AUDIO_S16) ? (const void *)input16 : (const void *)input32, input_len);
            SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamData() should succeed");
            SDL_FlushAudioStream(stream);

            SDL_memset(dst, 0xEE, MAX_OUTPUT);
            len = SDL_GetAudioStreamData(stream, dst + offset, MAX_OUTPUT - offset);
            if (offset == 0) {
                expected_len = len;
                SDLTest_AssertCheck(len > 1024 && len < MAX_OUTPUT - sample_size, "SDL_GetAudioStreamData() should return all of the data, got %d bytes", len);
            } else {
                SDLTest_AssertCheck(len == expected_len, "With an offset of %d, SDL_GetAudioStreamData() should return %d bytes, got %d", offset, expected_len, len);
                SDLTest_AssertCheck(SDL_memcmp(output + offset, expected, expected_len) == 0, "The data should be the same");
                SDLTest_AssertCheck(output[offset - 1] == 0xEE && output[offset + expected_len] == 0xEE, "Nothing should be written outside of the buffer");
            }
            SDL_DestroyAudioStream(stream);
        }
    }

    SDL_free(input16);
    SDL_free(input32);
    SDL_free(expected);
    SDL_free(output);

    return TEST_COMPLETED;
}

typedef struct
{
    SDL_AudioStream *stream;
    bool read;
    bool change_map;
    int num_completed;
    int nested_len;
    Sint16 nested[602];
} audio_CompletionTest;

static void SDLCALL audio_useStreamOnComplete(void *userdata, const void *buf, int len)
{
    static const int same[] = { 0, 0 };
    audio_CompletionTest *test = (audio_CompletionTest *)userdata;

    if (++test->num_completed > 1) {
        return;
    }
    if (test->read) {
        test->nested_len = SDL_GetAudioStreamData(test->stream, test->nested, sizeof(test->nested));
    }
    if (test->change_map) {
        const bool result = SDL_SetAudioStreamOutputChannelMap(test->stream, same, SDL_arraysize(same));
        SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamOutputChannelMap() should succeed in the callback");
    }
}

static void audio_checkStereoFrames(const char *what, const Sint16 *samples, int first, int end, int left, int right)
{
    int num_wrong = 0;
    int i;

    for (i = first; i < end; ++i) {
        if ((SDL_abs(samples[i * 2] - left) > 50 || SDL_abs(samples[i * 2 + 1] - right) > 50) && num_wrong++ == 0) {
            SDLTest_LogError("%s: frame #%d should be about (%d, %d), got (%d, %d)", what, i, left, right, samples[i * 2], samples[i * 2 + 1]);
        }
    }
    SDLTest_AssertCheck(num_wrong == 0, "%s: frames %d to %d should have the right values, %d are wrong", what, first, end - 1, num_wrong);
}

/**
 * Check reading from a stream while a completion callback uses the same stream
 *
 * \sa SDL_PutAudioStreamDataNoCopy
 * \sa SDL_GetAudioStreamData
 */
static int SDLCALL audio_useStreamInCompleteCallback(void *arg)
{
    enum { FIRST_FRAMES = 400, SECOND_FRAMES = 1600 };
    static const int swapped[] = { 1, 0 };
    static const struct
    {
        int input_freq;
        bool read;
        bool change_map;
    } tests[] = {
        { 24000, false, false },
        { 24000, true, false },
        { 24000, false, true },
        { 24000, true, true },
        { 48000, false, true }
    };
    const SDL_AudioSpec output_spec = { SDL_AUDIO_S16, 2, 48000 };
    static Sint16 first[FIRST_FRAMES * 2];
    static Sint16 second[SECOND_FRAMES * 2];
    static Sint16 output[4096 * 2];
    int i, j;

    for (i = 0; i < FIRST_FRAMES; ++i) {
        first[i * 2] = 1000;
        first[i * 2 + 1] = 2000;
    }
    for (i = 0; i < SECOND_FRAMES; ++i) {
        second[i * 2] = 11000;
        second[i * 2 + 1] = 12000;
    }

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const SDL_AudioSpec input_spec = { SDL_AUDIO_S16, 2, tests[i].input_freq };
        const int scale = output_spec.freq / input_spec.freq;
        const int change = FIRST_FRAMES * scale;
        const int num_frames = change + 701; /* odd, so that the next read starts between two input frames */
        const int len = num_frames * SDL_AUDIO_FRAMESIZE(output_spec);
        audio_CompletionTest test;
        int total, result_len;
        bool result;

        SDLTest_Log("Resample %d Hz to %d Hz, %s, %s", input_spec.freq, output_spec.freq,
                    tests[i].read ? "read in the callback" : "don't read", tests[i].change_map ? "change the channel map in the callback" : "keep the channel map");
        SDL_zero(test);
        test.read = tests[i].read;
        test.change_map = tests[i].change_map;
        test.stream = SDL_CreateAudioStream(&input_spec, &output_spec);
        SDLTest_AssertCheck(test.stream != NULL, "SDL_CreateAudioStream() should succeed");
        result = SDL_SetAudioStreamOutputChannelMap(test.stream, swapped, SDL_arraysize(swapped));
        SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamOutputChannelMap() should succeed");
        result = SDL_PutAudioStreamDataNoCopy(test.stream, first, sizeof(first), audio_useStreamOnComplete, &test);
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamDataNoCopy() should succeed");
        result = SDL_PutAudioStreamDataNoCopy(test.stream, second, sizeof(second), NULL, NULL);
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamDataNoCopy() should succeed");
        result = SDL_FlushAudioStream(test.stream);
        SDLTest_AssertCheck(result == true, "SDL_FlushAudioStream() should succeed");

        /* this read needs both buffers, so it calls the callback of the first one */
        total = result_len = SDL_GetAudioStreamData(test.stream, output, len);
        SDLTest_AssertCheck(result_len == len, "SDL_GetAudioStreamData() should return %d bytes, got %d", len, result_len);
        SDLTest_AssertCheck(test.num_completed == 1, "The callback should be called once, got %d", test.num_completed);
        audio_checkStereoFrames("First buffer", output, 16, change - 16, 2000, 1000);
        audio_checkStereoFrames("Second buffer", output, change + 16, num_frames, 12000, 11000);

        if (test.read) {
            SDLTest_AssertCheck(test.nested_len == sizeof(test.nested), "Reading in the callback should return %d bytes, got %d", (int)sizeof(test.nested), test.nested_len);
            audio_checkStereoFrames("Callback", test.nested, 16, SDL_arraysize(test.nested) / 2, 12000, 11000);
            total += test.nested_len;
        }

        /* the rest has the new channel map */
        result_len = SDL_GetAudioStreamData(test.stream, output, sizeof(output));
        total += result_len;
        j = (FIRST_FRAMES + SECOND_FRAMES) * scale * SDL_AUDIO_FRAMESIZE(output_spec);
        SDLTest_AssertCheck(total == j, "The stream should deliver %d bytes, got %d", j, total);
        audio_checkStereoFrames("Rest", output, 0, 100, test.change_map ? 11000 : 12000, 11000);

        SDL_DestroyAudioStream(test.stream);
    }

    return TEST_COMPLETED;
}

/**
 * Check reading from a stream in the callback for the last data before a flush
 *
 * \sa SDL_PutAudioStreamDataNoCopy
 * \sa SDL_FlushAudioStream
 */
static int SDLCALL audio_readInCompleteCallbackAfterFlush(void *arg)
{
    enum { FIRST_FRAMES = 400, SECOND_FRAMES = 1600 };
    static const int freqs[] = { 24000, 48000 };
    const SDL_AudioSpec output_spec = { SDL_AUDIO_S16, 2, 48000 };
    static Sint16 first[FIRST_FRAMES * 2];
    static Sint16 second[SECOND_FRAMES * 2];
    static Sint16 output[4096 * 2];
    int i;

    for (i = 0; i < FIRST_FRAMES; ++i) {
        first[i * 2] = 1000;
        first[i * 2 + 1] = 2000;
    }
    for (i = 0; i < SECOND_FRAMES; ++i) {
        second[i * 2] = 11000;
        second[i * 2 + 1] = 12000;
    }

    for (i = 0; i < SDL_arraysize(freqs); ++i) {
        const SDL_AudioSpec input_spec = { SDL_AUDIO_S16, 2, freqs[i] };
        const int scale = output_spec.freq / input_spec.freq;
        const int change = FIRST_FRAMES * scale;
        const int num_frames = change + 701;
        const int len = num_frames * SDL_AUDIO_FRAMESIZE(output_spec);
        const int all = (FIRST_FRAMES + SECOND_FRAMES) * scale * SDL_AUDIO_FRAMESIZE(output_spec);
        audio_CompletionTest test;
        int total, result_len;
        bool result;

        SDLTest_Log("Resample %d Hz to %d Hz", input_spec.freq, output_spec.freq);
        SDL_zero(test);
        test.read = true;
        test.stream = SDL_CreateAudioStream(&input_spec, &output_spec);
        SDLTest_AssertCheck(test.stream != NULL, "SDL_CreateAudioStream() should succeed");
        result = SDL_PutAudioStreamDataNoCopy(test.stream, first, sizeof(first), audio_useStreamOnComplete, &test);
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamDataNoCopy() should succeed");
        result = SDL_FlushAudioStream(test.stream);
        SDLTest_AssertCheck(result == true, "SDL_FlushAudioStream() should succeed");
        result = SDL_PutAudioStreamDataNoCopy(test.stream, second, sizeof(second), NULL, NULL);
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamDataNoCopy() should succeed");
        result = SDL_FlushAudioStream(test.stream);
        SDLTest_AssertCheck(result == true, "SDL_FlushAudioStream() should succeed");

        /* the order of the data is: first buffer, read in the callback, second buffer */
        total = result_len = SDL_GetAudioStreamData(test.stream, output, len);
        SDLTest_AssertCheck(result_len == len, "SDL_GetAudioStreamData() should return %d bytes, got %d", len, result_len);
        SDLTest_AssertCheck(test.num_completed == 1, "The callback should be called once, got %d", test.num_completed);
        audio_checkStereoFrames("First buffer", output, 16, change - 16, 1000, 2000);
        audio_checkStereoFrames("Second buffer", output, change + 16, num_frames, 11000, 12000);
        SDLTest_AssertCheck(test.nested_len == sizeof(test.nested), "Reading in the callback should return %d bytes, got %d", (int)sizeof(test.nested), test.nested_len);
        audio_checkStereoFrames("Callback", test.nested, 16, SDL_arraysize(test.nested) / 2, 11000, 12000);
        total += test.nested_len;

        result_len = SDL_GetAudioStreamData(test.stream, output, sizeof(output));
        total += result_len;
        SDLTest_AssertCheck(total == all, "The stream should deliver %d bytes, got %d", all, total);
        audio_checkStereoFrames("Rest", output, 0, 100, 11000, 12000);

        SDL_DestroyAudioStream(test.stream);
    }

    return TEST_COMPLETED;
}

static void SDLCALL audio_putAndReadOnComplete(void *userdata, const void *buf, int len)
{
    audio_CompletionTest *test = (audio_CompletionTest *)userdata;

    if (++test->num_completed == 1) {
        const bool result = SDL_PutAudioStreamDataNoCopy(test->stream, buf, len, audio_putAndReadOnComplete, test);
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamDataNoCopy() should succeed in the callback");
        test->nested_len = SDL_GetAudioStreamData(test->stream, test->nested, sizeof(test->nested));
    }
}

/**
 * Check a completion callback that starts a sound again and reads from it when the stream is cleared
 *
 * \sa SDL_PutAudioStreamDataNoCopy
 * \sa SDL_ClearAudioStream
 */
static int SDLCALL audio_readInCompleteCallbackOfClear(void *arg)
{
    enum { NUM_FRAMES = 800 };
    static const int freqs[] = { 24000, 48000 };
    const SDL_AudioSpec output_spec = { SDL_AUDIO_S16, 2, 48000 };
    static Sint16 samples[NUM_FRAMES * 2];
    static Sint16 output[2048 * 2];
    int i;

    for (i = 0; i < NUM_FRAMES; ++i) {
        samples[i * 2] = 11000;
        samples[i * 2 + 1] = 12000;
    }

    for (i = 0; i < SDL_arraysize(freqs); ++i) {
        const SDL_AudioSpec input_spec = { SDL_AUDIO_S16, 2, freqs[i] };
        const int all = NUM_FRAMES * (output_spec.freq / input_spec.freq) * SDL_AUDIO_FRAMESIZE(output_spec);
        const int first_len = 201 * SDL_AUDIO_FRAMESIZE(output_spec);
        audio_CompletionTest test;
        int result_len;
        bool result;

        SDLTest_Log("Resample %d Hz to %d Hz", input_spec.freq, output_spec.freq);
        SDL_zero(test);
        test.stream = SDL_CreateAudioStream(&input_spec, &output_spec);
        SDLTest_AssertCheck(test.stream != NULL, "SDL_CreateAudioStream() should succeed");
        result = SDL_PutAudioStreamDataNoCopy(test.stream, samples, sizeof(samples), audio_putAndReadOnComplete, &test);
        SDLTest_AssertCheck(result == true, "SDL_PutAudioStreamDataNoCopy() should succeed");
        result_len = SDL_GetAudioStreamData(test.stream, output, first_len);
        SDLTest_AssertCheck(result_len == first_len, "SDL_GetAudioStreamData() should return %d bytes, got %d", first_len, result_len);
        SDLTest_AssertCheck(test.num_completed == 0, "The callback shouldn't be called yet, got %d calls", test.num_completed);

        result = SDL_ClearAudioStream(test.stream);
        SDLTest_AssertCheck(result == true, "SDL_ClearAudioStream() should succeed");
        SDLTest_AssertCheck(test.num_completed == 1, "The callback should be called once, got %d", test.num_completed);
        SDLTest_AssertCheck(test.nested_len == sizeof(test.nested), "Reading in the callback should return %d bytes, got %d", (int)sizeof(test.nested), test.nested_len);
        audio_checkStereoFrames("Callback", test.nested, 16, SDL_arraysize(test.nested) / 2, 11000, 12000);

        /* this goes on where the callback stopped */
        result = SDL_FlushAudioStream(test.stream);
        SDLTest_AssertCheck(result == true, "SDL_FlushAudioStream() should succeed");
        result_len = SDL_GetAudioStreamData(test.stream, output, sizeof(output));
        SDLTest_AssertCheck(test.nested_len + result_len == all, "The stream should deliver %d bytes, got %d", all, test.nested_len + result_len);
        audio_checkStereoFrames("Rest", output, 0, 100, 11000, 12000);

        SDL_DestroyAudioStream(test.stream);
        SDLTest_AssertCheck(test.num_completed == 2, "The callback should be called for both buffers, got %d calls", test.num_completed);
    }

    return TEST_COMPLETED;
}

/**
 * The tests below need a device that takes and delivers data on every machine.
 */
static bool audio_haveDummyDevices(void)
{
    const char *driver = SDL_GetCurrentAudioDriver();

    if (!driver || SDL_strcmp(driver, "dummy") != 0) {
        SDLTest_Log("Skipped: needs the dummy audio driver, but the current driver is '%s'", driver ? driver : "(null)");
        return false;
    }
#ifdef SDL_PLATFORM_EMSCRIPTEN
    SDLTest_Log("Skipped: the audio devices don't run while a test waits for them");
    return false;
#else
    return true;
#endif
}

/**
 * Waits until at least `len` bytes can be read from the stream.
 */
static bool audio_waitForStreamData(SDL_AudioStream *stream, int len)
{
    const Uint64 timeout = SDL_GetTicks() + 10000;

    while (SDL_GetAudioStreamAvailable(stream) < len) {
        if (SDL_GetTicks() >= timeout) {
            return false;
        }
        SDL_Delay(1);
    }
    return true;
}

/**
 * Check that recording goes on after the gain of the device was changed
 *
 * \sa SDL_SetAudioDeviceGain
 */
static int SDLCALL audio_recordingDeviceGain(void *arg)
{
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_S16, SDL_AUDIO_F32 };
    int i;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const SDL_AudioSpec spec = { formats[i], 2, 48000 };
        const char *format_name = SDL_GetAudioFormatName(formats[i]);
        SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, NULL, NULL);
        SDL_AudioDeviceID device;
        float gain;
        bool result;

        SDLTest_AssertCheck(stream != NULL, "Open a %s recording device: %s", format_name, stream ? "ok" : SDL_GetError());
        if (!stream) {
            return TEST_ABORTED;
        }
        device = SDL_GetAudioStreamDevice(stream);

        result = SDL_SetAudioDeviceGain(device, 0.5f);
        SDLTest_AssertCheck(result == true, "SDL_SetAudioDeviceGain(0.5) should succeed");
        gain = SDL_GetAudioDeviceGain(device);
        SDLTest_AssertCheck(gain == 0.5f, "SDL_GetAudioDeviceGain() should return 0.5, got %f", gain);

        result = SDL_ResumeAudioStreamDevice(stream);
        SDLTest_AssertCheck(result == true, "SDL_ResumeAudioStreamDevice() should succeed");
        result = audio_waitForStreamData(stream, 1);
        SDLTest_AssertCheck(result == true, "The device should deliver data with a gain of 0.5");

        SDL_DestroyAudioStream(stream);
    }

    return TEST_COMPLETED;
}

static void SDLCALL audio_countingPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    SDL_AddAtomicInt((SDL_AtomicInt *)userdata, 1);
}

/**
 * Waits until the audio thread has called the callback that increments `counter`.
 */
static bool audio_waitForCallback(SDL_AtomicInt *counter)
{
    const Uint64 timeout = SDL_GetTicks() + 10000;

    SDL_SetAtomicInt(counter, 0);
    while (SDL_GetAtomicInt(counter) == 0) {
        if (SDL_GetTicks() >= timeout) {
            return false;
        }
        SDL_Delay(1);
    }
    return true;
}

/**
 * Check that a postmix callback survives when a second user needs a better format from the same device
 *
 * \sa SDL_SetAudioPostmixCallback
 * \sa SDL_OpenAudioDevice
 */
static int SDLCALL audio_postmixAfterReopen(void *arg)
{
    static const SDL_AudioDeviceID devices[] = { SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING };
    int i;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        const char *type = (devices[i] == SDL_AUDIO_DEVICE_DEFAULT_RECORDING) ? "recording" : "playback";
        const SDL_AudioSpec low = { SDL_AUDIO_S16, 2, 22050 };
        SDL_AudioDeviceID first, without_postmix, second;
        SDL_AtomicInt calls;
        SDL_AudioSpec spec;
        int freq;
        bool result;

        SDL_SetAtomicInt(&calls, 0);
        SDL_zero(spec);

        first = SDL_OpenAudioDevice(devices[i], &low);
        SDLTest_AssertCheck(first != 0, "Open the %s device: %s", type, first ? "ok" : SDL_GetError());
        result = SDL_SetAudioPostmixCallback(first, audio_countingPostmix, &calls);
        SDLTest_AssertCheck(result == true, "SDL_SetAudioPostmixCallback() should succeed");
        result = audio_waitForCallback(&calls);
        SDLTest_AssertCheck(result == true, "The postmix callback should run");
        without_postmix = SDL_OpenAudioDevice(devices[i], &low);
        SDLTest_AssertCheck(without_postmix != 0, "Open the %s device again: %s", type, without_postmix ? "ok" : SDL_GetError());

        /* the test program may have the playback device open already, so take the format that it has */
        result = SDL_GetAudioDeviceFormat(first, &spec, NULL);
        SDLTest_AssertCheck(result == true, "SDL_GetAudioDeviceFormat() should succeed");
        freq = spec.freq + 1000;
        spec.freq = freq;
        second = SDL_OpenAudioDevice(devices[i], &spec);
        SDLTest_AssertCheck(second != 0, "Open the %s device at %d Hz: %s", type, freq, second ? "ok" : SDL_GetError());
        SDL_GetAudioDeviceFormat(first, &spec, NULL);
        SDLTest_AssertCheck(spec.freq == freq, "The device should now run at %d Hz, got %d Hz", freq, spec.freq);
        result = audio_waitForCallback(&calls);
        SDLTest_AssertCheck(result == true, "The postmix callback should still run");

        SDL_CloseAudioDevice(second);
        SDL_CloseAudioDevice(without_postmix);
        SDL_CloseAudioDevice(first);
    }

    return TEST_COMPLETED;
}

static void SDLCALL audio_storeTotalAmount(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    SDL_SetAtomicInt((SDL_AtomicInt *)userdata, total_amount);
}

/**
 * Check that a postmix callback on a recording device doesn't affect others that use the same hardware
 *
 * \sa SDL_OpenAudioDevice
 * \sa SDL_SetAudioPostmixCallback
 */
static int SDLCALL audio_recordingSharedDevice(void *arg)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioDeviceID devices[2] = { 0, 0 };
    SDL_AudioStream *streams[2] = { NULL, NULL };
    SDL_AtomicInt amounts[2];
    SDL_AtomicInt calls;
    SDL_AudioSpec device_spec;
    int sample_frames = 0;
    int num_postmix;
    int expected;
    int i;
    bool result;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    SDL_zero(amounts);
    SDL_zero(calls);

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        devices[i] = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);
        SDLTest_AssertCheck(devices[i] != 0, "Open recording device #%d: %s", i, devices[i] ? "ok" : SDL_GetError());
        streams[i] = SDL_CreateAudioStream(&spec, &spec);
        SDL_SetAudioStreamPutCallback(streams[i], audio_storeTotalAmount, &amounts[i]);
        result = SDL_BindAudioStream(devices[i], streams[i]);
        SDLTest_AssertCheck(result == true, "SDL_BindAudioStream() should succeed");
    }

    result = SDL_GetAudioDeviceFormat(devices[0], &device_spec, &sample_frames);
    SDLTest_AssertCheck(result == true, "SDL_GetAudioDeviceFormat() should succeed");
    expected = sample_frames * SDL_AUDIO_FRAMESIZE(spec);

    for (num_postmix = 0; num_postmix <= SDL_arraysize(devices); ++num_postmix) {
        if (num_postmix > 0) {
            /* start with the newer device */
            result = SDL_SetAudioPostmixCallback(devices[SDL_arraysize(devices) - num_postmix], audio_countingPostmix, &calls);
            SDLTest_AssertCheck(result == true, "SDL_SetAudioPostmixCallback() should succeed");
        }
        for (i = 0; i < SDL_arraysize(devices); ++i) {
            int amount;
            result = audio_waitForCallback(&amounts[i]);
            SDLTest_AssertCheck(result == true, "Stream #%d should get data", i);
            amount = SDL_GetAtomicInt(&amounts[i]);
            SDLTest_AssertCheck(amount == expected, "Stream #%d should get %d bytes per buffer with %d postmix callbacks, got %d", i, expected, num_postmix, amount);
        }
    }

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        SDL_CloseAudioDevice(devices[i]);
        SDL_DestroyAudioStream(streams[i]);
    }

    return TEST_COMPLETED;
}

/**
 * Check that a device isn't opened with more channels than audio streams can handle
 *
 * \sa SDL_OpenAudioDevice
 * \sa SDL_HINT_AUDIO_CHANNELS
 */
static int SDLCALL audio_openDeviceManyChannels(void *arg)
{
    static const SDL_AudioDeviceID devices[] = { SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING };
    static const int channels[] = { 8, 9, 10, 100 };
    const SDL_AudioSpec stereo = { SDL_AUDIO_S16, 2, 48000 };
    int i, j, use_hint;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        const bool recording = (devices[i] == SDL_AUDIO_DEVICE_DEFAULT_RECORDING);
        for (j = 0; j < SDL_arraysize(channels); ++j) {
            for (use_hint = 0; use_hint < 2; ++use_hint) {
                const SDL_AudioSpec request = { SDL_AUDIO_S16, channels[j], 48000 };
                SDL_AudioStream *stream = NULL;
                SDL_AudioDeviceID device;
                SDL_AudioSpec spec;
                bool result;

                if (use_hint) {
                    char value[16];
                    SDL_snprintf(value, sizeof(value), "%d", channels[j]);
                    SDL_SetHint(SDL_HINT_AUDIO_CHANNELS, value);
                }
                device = SDL_OpenAudioDevice(devices[i], use_hint ? NULL : &request);
                SDL_ResetHint(SDL_HINT_AUDIO_CHANNELS);

                SDLTest_AssertCheck(device != 0, "Open a %s device, asking for %d channels with a %s: %s", recording ? "recording" : "playback",
                                    channels[j], use_hint ? "hint" : "spec", device ? "ok" : SDL_GetError());
                SDL_zero(spec);
                result = SDL_GetAudioDeviceFormat(device, &spec, NULL);
                SDLTest_AssertCheck(result == true, "SDL_GetAudioDeviceFormat() should succeed");
                SDLTest_AssertCheck(spec.channels == 8, "The device should have 8 channels, got %d", spec.channels);

                /* don't let the device run with a format that streams can't have */
                if (spec.channels == 8) {
                    stream = SDL_CreateAudioStream(&stereo, &stereo);
                    result = SDL_BindAudioStream(device, stream);
                    SDLTest_AssertCheck(result == true, "SDL_BindAudioStream() should succeed");
                    if (recording) {
                        result = audio_waitForStreamData(stream, 1);
                        SDLTest_AssertCheck(result == true, "The device should deliver data");
                    }
                }
                SDL_CloseAudioDevice(device);
                SDL_DestroyAudioStream(stream);
            }
        }
    }

    return TEST_COMPLETED;
}

static float audio_getTestSample(int channel)
{
    return (channel + 1) * 0.0625f;
}

static void SDLCALL audio_fillPostmix(void *userdata, const SDL_AudioSpec *spec, float *buffer, int buflen)
{
    const int num_samples = buflen / (int)sizeof(*buffer);
    int i;

    for (i = 0; i < num_samples; ++i) {
        buffer[i] = audio_getTestSample(i % spec->channels);
    }
}

/**
 * Records with an input channel map and checks what the stream delivers. The dummy driver records
 * silence, a postmix callback can replace it with a different value for each channel.
 */
static void audio_checkRecordingChannelMap(SDL_AudioFormat format, bool with_postmix, const int *map, int channels)
{
    const SDL_AudioSpec device_spec = { format, channels, 48000 };
    const SDL_AudioSpec stream_spec = { SDL_AUDIO_F32, channels, 48000 };
    SDL_AudioDeviceID device;
    SDL_AudioStream *stream;
    float frame[8];
    bool result;
    int len;
    int i;

    SDLTest_Log("Recording as %s, %d channels, %s postmix callback", SDL_GetAudioFormatName(format), channels, with_postmix ? "with" : "without");

    device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &device_spec);
    SDLTest_AssertCheck(device != 0, "SDL_OpenAudioDevice() should succeed: %s", device ? "ok" : SDL_GetError());
    SDL_PauseAudioDevice(device);
    if (with_postmix) {
        result = SDL_SetAudioPostmixCallback(device, audio_fillPostmix, NULL);
        SDLTest_AssertCheck(result == true, "SDL_SetAudioPostmixCallback() should succeed");
    }

    stream = SDL_CreateAudioStream(&stream_spec, &stream_spec);
    result = SDL_BindAudioStream(device, stream);
    SDLTest_AssertCheck(result == true, "SDL_BindAudioStream() should succeed");
    result = SDL_SetAudioStreamInputChannelMap(stream, map, channels);
    SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamInputChannelMap() should succeed");

    SDL_ResumeAudioDevice(device);
    len = channels * (int)sizeof(*frame);
    result = audio_waitForStreamData(stream, len);
    SDLTest_AssertCheck(result == true, "The device should deliver data");
    SDL_zeroa(frame);
    i = SDL_GetAudioStreamData(stream, frame, len);
    SDLTest_AssertCheck(i == len, "SDL_GetAudioStreamData() should return %d, got %d", len, i);
    for (i = 0; i < channels; ++i) {
        const float expected = with_postmix ? audio_getTestSample(map[i]) : 0.0f;
        SDLTest_AssertCheck(frame[i] == expected, "Channel %d comes from channel %d, expected %g, got %g", i, map[i], expected, frame[i]);
    }

    SDL_CloseAudioDevice(device);
    SDL_DestroyAudioStream(stream);
}

/**
 * Check that a stream that is bound to a float recording device can have a channel map
 *
 * \sa SDL_SetAudioStreamInputChannelMap
 */
static int SDLCALL audio_recordingChannelMapFloat(void *arg)
{
    static const int left_only[] = { 0, 0 };
    static const int right_only[] = { 1, 1 };

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    audio_checkRecordingChannelMap(SDL_AUDIO_F32, false, left_only, 2);
    audio_checkRecordingChannelMap(SDL_AUDIO_F32, true, left_only, 2);
    audio_checkRecordingChannelMap(SDL_AUDIO_F32, true, right_only, 2);
    audio_checkRecordingChannelMap(SDL_AUDIO_S16, false, right_only, 2);

    return TEST_COMPLETED;
}

/**
 * Check that an input channel map doesn't damage data that a postmix callback got as float
 *
 * \sa SDL_SetAudioStreamInputChannelMap
 * \sa SDL_SetAudioPostmixCallback
 */
static int SDLCALL audio_recordingChannelMapPostmix(void *arg)
{
    static const int left_only[] = { 0, 0 };
    static const int right_only[] = { 1, 1 };
    static const int no_map[] = { 0, 1 };
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_U8, SDL_AUDIO_S16, SDL_AUDIO_S32 };
    int i;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        audio_checkRecordingChannelMap(formats[i], true, no_map, 2);
        audio_checkRecordingChannelMap(formats[i], true, left_only, 2);
        audio_checkRecordingChannelMap(formats[i], true, right_only, 2);
    }

    return TEST_COMPLETED;
}

/**
 * Check that the input channel map of a stream that is bound to a recording device is applied once
 *
 * \sa SDL_SetAudioStreamInputChannelMap
 */
static int SDLCALL audio_recordingChannelMapSwap(void *arg)
{
    static const int stereo[] = { 1, 0 };
    static const int quad[] = { 2, 3, 0, 1 };
    static const int quad_partly_muted[] = { 1, 0, -1, 3 };
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_S16, SDL_AUDIO_F32 };
    int i;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        audio_checkRecordingChannelMap(formats[i], true, stereo, 2);
        audio_checkRecordingChannelMap(formats[i], true, quad, 4);
        audio_checkRecordingChannelMap(formats[i], true, quad_partly_muted, 4);
    }

    return TEST_COMPLETED;
}

/**
 * Checks the channel map at the device's end of a stream. `expected` is NULL for the default.
 */
static void audio_checkDeviceChannelMap(SDL_AudioStream *stream, bool recording, const int *expected, int channels, const char *when)
{
    int count = 0;
    int *map = recording ? SDL_GetAudioStreamInputChannelMap(stream, &count) : SDL_GetAudioStreamOutputChannelMap(stream, &count);

    SDLTest_AssertCheck(count == channels, "The stream should have %d channels %s, got %d", channels, when, count);
    SDLTest_AssertCheck((map != NULL) == (expected != NULL), "The stream should %s a channel map %s", expected ? "have" : "not have", when);
    if (map && expected && count == channels) {
        const bool equal = (SDL_memcmp(map, expected, channels * sizeof(*map)) == 0);
        SDLTest_AssertCheck(equal, "The channel map should be the same %s", when);
    }
    SDL_free(map);
}

static bool audio_setDeviceChannelMap(SDL_AudioStream *stream, bool recording, const int *map, int channels)
{
    return recording ? SDL_SetAudioStreamInputChannelMap(stream, map, channels) : SDL_SetAudioStreamOutputChannelMap(stream, map, channels);
}

/**
 * Check that a stream keeps its channel map while other things change on the device that it is bound to
 *
 * \sa SDL_SetAudioStreamInputChannelMap
 * \sa SDL_SetAudioStreamOutputChannelMap
 */
static int SDLCALL audio_boundStreamChannelMap(void *arg)
{
    static const SDL_AudioDeviceID devices[] = { SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING };
    const SDL_AudioSpec stereo = { SDL_AUDIO_S16, 2, 22050 };
    int i, pass;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        const bool recording = (devices[i] == SDL_AUDIO_DEVICE_DEFAULT_RECORDING);

        for (pass = 0; pass < 2; ++pass) {
            SDL_AudioDeviceID device, other_device;
            SDL_AudioStream *stream, *other_stream;
            const int *expected;
            SDL_AudioSpec spec;
            SDL_AtomicInt calls;
            int reversed[8];
            int channels;
            int ch;
            bool result;

            SDL_SetAtomicInt(&calls, 0);
            device = SDL_OpenAudioDevice(devices[i], &stereo);
            SDLTest_AssertCheck(device != 0, "SDL_OpenAudioDevice() should succeed: %s", device ? "ok" : SDL_GetError());

            /* the test program may have the playback device open already, so take the format that it has */
            SDL_zero(spec);
            result = SDL_GetAudioDeviceFormat(device, &spec, NULL);
            SDLTest_AssertCheck(result == true, "SDL_GetAudioDeviceFormat() should succeed");
            channels = spec.channels;
            SDLTest_AssertCheck(channels >= 2 && channels <= 8, "The device should have 2 to 8 channels, got %d", channels);
            if (channels < 2 || channels > 8) {
                SDL_CloseAudioDevice(device);
                return TEST_ABORTED;
            }
            for (ch = 0; ch < channels; ++ch) {
                reversed[ch] = channels - 1 - ch;
            }
            expected = (pass == 0) ? reversed : NULL;
            SDLTest_Log("%s device with %d channels, %s", recording ? "Recording" : "Playback", channels, expected ? "reversed" : "no channel map");

            stream = SDL_CreateAudioStream(&stereo, &stereo);
            other_stream = SDL_CreateAudioStream(&stereo, &stereo);
            result = SDL_BindAudioStream(device, stream);
            SDLTest_AssertCheck(result == true, "SDL_BindAudioStream() should succeed");
            result = audio_setDeviceChannelMap(stream, recording, reversed, channels);
            SDLTest_AssertCheck(result == true, "Setting the channel map of a bound stream should succeed");
            if (!expected) {
                result = audio_setDeviceChannelMap(stream, recording, NULL, channels);
                SDLTest_AssertCheck(result == true, "Removing the channel map of a bound stream should succeed");
            }
            audio_checkDeviceChannelMap(stream, recording, expected, channels, "after setting it");

            result = SDL_SetAudioDeviceGain(device, 0.5f);
            SDLTest_AssertCheck(result == true, "SDL_SetAudioDeviceGain() should succeed");
            audio_checkDeviceChannelMap(stream, recording, expected, channels, "after changing the gain of the device");

            result = SDL_SetAudioPostmixCallback(device, audio_countingPostmix, &calls);
            SDLTest_AssertCheck(result == true, "SDL_SetAudioPostmixCallback() should succeed");
            audio_checkDeviceChannelMap(stream, recording, expected, channels, "after setting a postmix callback");

            result = SDL_BindAudioStream(device, other_stream);
            SDLTest_AssertCheck(result == true, "SDL_BindAudioStream() should succeed");
            audio_checkDeviceChannelMap(stream, recording, expected, channels, "after binding another stream");
            audio_checkDeviceChannelMap(other_stream, recording, NULL, channels, "when only the other one may have it");
            result = audio_setDeviceChannelMap(other_stream, recording, reversed, channels);
            SDLTest_AssertCheck(result == true, "Setting the channel map of a bound stream should succeed");
            SDL_UnbindAudioStream(other_stream);
            audio_checkDeviceChannelMap(stream, recording, expected, channels, "after unbinding the other stream");
            result = SDL_BindAudioStream(device, other_stream);
            SDLTest_AssertCheck(result == true, "SDL_BindAudioStream() should succeed");
            audio_checkDeviceChannelMap(other_stream, recording, NULL, channels, "after it was bound again");
            SDL_UnbindAudioStream(other_stream);

            other_device = SDL_OpenAudioDevice(devices[i], &spec);
            SDLTest_AssertCheck(other_device != 0, "SDL_OpenAudioDevice() should succeed: %s", other_device ? "ok" : SDL_GetError());
            audio_checkDeviceChannelMap(stream, recording, expected, channels, "after opening the device again");
            SDL_CloseAudioDevice(other_device);
            audio_checkDeviceChannelMap(stream, recording, expected, channels, "after closing the second one");

            spec.freq += 1000;
            other_device = SDL_OpenAudioDevice(devices[i], &spec);
            SDLTest_AssertCheck(other_device != 0, "SDL_OpenAudioDevice() should succeed: %s", other_device ? "ok" : SDL_GetError());
            audio_checkDeviceChannelMap(stream, recording, expected, channels, "after opening the device with a higher sample rate");
            SDL_CloseAudioDevice(other_device);

            if (channels < 8) {
                /* the map doesn't fit anymore */
                ++spec.channels;
                other_device = SDL_OpenAudioDevice(devices[i], &spec);
                SDLTest_AssertCheck(other_device != 0, "SDL_OpenAudioDevice() should succeed: %s", other_device ? "ok" : SDL_GetError());
                audio_checkDeviceChannelMap(stream, recording, NULL, channels + 1, "after opening the device with more channels");
                SDL_CloseAudioDevice(other_device);
            }

            SDL_CloseAudioDevice(device);
            SDL_DestroyAudioStream(stream);
            SDL_DestroyAudioStream(other_stream);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Check that a device reports the same preferred format before it was opened and after it was closed
 *
 * \sa SDL_GetAudioDeviceFormat
 */
static int SDLCALL audio_closedDeviceFormat(void *arg)
{
    const SDL_AudioSpec request = { SDL_AUDIO_U8, 1, 8000 };
    SDL_AudioDeviceID *devices;
    SDL_AudioDeviceID opened;
    SDL_AudioSpec before, after;
    int frames_before = 0;
    int frames_after = 0;
    int count = 0;
    bool result;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    /* the test program may have the playback device open, but not this one */
    devices = SDL_GetAudioRecordingDevices(&count);
    SDLTest_AssertCheck(devices != NULL && count > 0, "There should be a recording device");
    if (!devices || count <= 0) {
        SDL_free(devices);
        return TEST_ABORTED;
    }

    SDL_zero(before);
    SDL_zero(after);
    result = SDL_GetAudioDeviceFormat(devices[0], &before, &frames_before);
    SDLTest_AssertCheck(result == true, "SDL_GetAudioDeviceFormat() should succeed before opening the device");
    SDLTest_AssertCheck(frames_before > 0, "The device should have a buffer size before opening it, got %d", frames_before);

    opened = SDL_OpenAudioDevice(devices[0], &request);
    SDLTest_AssertCheck(opened != 0, "SDL_OpenAudioDevice() should succeed: %s", opened ? "ok" : SDL_GetError());
    SDL_CloseAudioDevice(opened);

    result = SDL_GetAudioDeviceFormat(devices[0], &after, &frames_after);
    SDLTest_AssertCheck(result == true, "SDL_GetAudioDeviceFormat() should succeed after closing the device");
    SDLTest_AssertCheck(after.format == before.format && after.channels == before.channels && after.freq == before.freq,
                        "The format should be the same as before, %s, %d channels, %d Hz, got %s, %d channels, %d Hz",
                        SDL_GetAudioFormatName(before.format), before.channels, before.freq,
                        SDL_GetAudioFormatName(after.format), after.channels, after.freq);
    SDLTest_AssertCheck(frames_after == frames_before, "The buffer size should be the same as before, %d, got %d", frames_before, frames_after);

    SDL_free(devices);

    return TEST_COMPLETED;
}

#define AUDIO_GUARD_SIZE 16

/* Memory functions that clear the blocks that this thread frees, as if they were used for something else right away,
   that fill new blocks, and that notice when something is written behind a block */
static struct
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;
    SDL_ThreadID thread;
    struct
    {
        void *mem;
        size_t size;
    } blocks[256];
    bool damaged;
} audio_memory;

static void audio_checkBlock(int i)
{
    const Uint8 *guard = (const Uint8 *)audio_memory.blocks[i].mem + audio_memory.blocks[i].size;
    int j;

    for (j = 0; j < AUDIO_GUARD_SIZE; ++j) {
        if (guard[j] != 0xA5) {
            audio_memory.damaged = true;
        }
    }
}

static void audio_trackBlock(void *old_mem, void *mem, size_t size)
{
    int i;

    if (SDL_GetCurrentThreadID() == audio_memory.thread) {
        for (i = 0; i < SDL_arraysize(audio_memory.blocks); ++i) {
            if (audio_memory.blocks[i].mem == old_mem) {
                if (mem) {
                    SDL_memset((Uint8 *)mem + size, 0xA5, AUDIO_GUARD_SIZE);
                }
                audio_memory.blocks[i].mem = mem;
                audio_memory.blocks[i].size = size;
                break;
            }
        }
    }
}

static void *SDLCALL audio_trackingMalloc(size_t size)
{
    void *mem = audio_memory.malloc_func(size + AUDIO_GUARD_SIZE);
    if (mem) {
        SDL_memset(mem, 0xCD, size);
    }
    audio_trackBlock(NULL, mem, size);
    return mem;
}

static void *SDLCALL audio_trackingCalloc(size_t nmemb, size_t size)
{
    void *mem = audio_memory.calloc_func(1, nmemb * size + AUDIO_GUARD_SIZE);
    audio_trackBlock(NULL, mem, nmemb * size);
    return mem;
}

static void *SDLCALL audio_trackingRealloc(void *old_mem, size_t size)
{
    void *mem;
    int i;

    if (old_mem && SDL_GetCurrentThreadID() == audio_memory.thread) {
        for (i = 0; i < SDL_arraysize(audio_memory.blocks); ++i) {
            if (audio_memory.blocks[i].mem == old_mem) {
                audio_checkBlock(i);
                break;
            }
        }
    }
    mem = audio_memory.realloc_func(old_mem, size + AUDIO_GUARD_SIZE);
    if (mem) {
        audio_trackBlock(old_mem, mem, size);
    }
    return mem;
}

static void SDLCALL audio_trackingFree(void *mem)
{
    int i;

    if (mem && SDL_GetCurrentThreadID() == audio_memory.thread) {
        for (i = 0; i < SDL_arraysize(audio_memory.blocks); ++i) {
            if (audio_memory.blocks[i].mem == mem) {
                audio_checkBlock(i);
                SDL_memset(mem, 0, audio_memory.blocks[i].size);
                audio_memory.blocks[i].mem = NULL;
                break;
            }
        }
    }
    audio_memory.free_func(mem);
}

static void audio_startTrackingMemory(void)
{
    SDL_zero(audio_memory);
    SDL_GetMemoryFunctions(&audio_memory.malloc_func, &audio_memory.calloc_func, &audio_memory.realloc_func, &audio_memory.free_func);
    audio_memory.thread = SDL_GetCurrentThreadID();
    SDL_SetMemoryFunctions(audio_trackingMalloc, audio_trackingCalloc, audio_trackingRealloc, audio_trackingFree);
}

/* Returns false if something was written behind a block. */
static bool audio_stopTrackingMemory(void)
{
    int i;

    for (i = 0; i < SDL_arraysize(audio_memory.blocks); ++i) {
        if (audio_memory.blocks[i].mem) {
            audio_checkBlock(i);
        }
    }
    SDL_SetMemoryFunctions(audio_memory.malloc_func, audio_memory.calloc_func, audio_memory.realloc_func, audio_memory.free_func);
    return !audio_memory.damaged;
}

/* What an app needs to play the same buffer several times with SDL_PutAudioStreamDataNoCopy() */
typedef struct
{
    SDL_AudioStream *stream;
    const void *buf;
    int len;
    int repeats;
    int completed;
} audio_RepeatedBuffer;

static void SDLCALL audio_putBufferAgain(void *userdata, const void *buf, int len)
{
    audio_RepeatedBuffer *repeated = (audio_RepeatedBuffer *)userdata;

    ++repeated->completed;
    if (repeated->repeats > 0) {
        --repeated->repeats;
        SDL_PutAudioStreamDataNoCopy(repeated->stream, repeated->buf, repeated->len, audio_putBufferAgain, repeated);
    }
}

/**
 * Check that the input channel map is applied to all the data that is read at once
 *
 * \sa SDL_SetAudioStreamInputChannelMap
 */
static int SDLCALL audio_inputChannelMapQueuedTracks(void *arg)
{
    static const int swapped[] = { 1, 0 };
    static const int freqs[] = { 48000, 22050 };
    const SDL_AudioSpec dst_spec = { SDL_AUDIO_S16, 2, 48000 };
    Sint16 input[480 * 2];
    Sint16 output[1024 * 2];
    audio_RepeatedBuffer repeated;
    SDL_AudioStream *stream;
    int i, j, result;

    for (i = 0; i < SDL_arraysize(input); i += 2) {
        input[i] = 10000;
        input[i + 1] = -20000;
    }

    SDLTest_Log("Data that is put into the stream during the read, without the channel map");
    stream = SDL_CreateAudioStream(&dst_spec, &dst_spec);
    SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");
    if (!stream) {
        return TEST_ABORTED;
    }
    SDL_zero(repeated);
    repeated.stream = stream;
    repeated.buf = input;
    repeated.len = 100 * SDL_AUDIO_FRAMESIZE(dst_spec);
    repeated.repeats = 3;
    result = SDL_SetAudioStreamInputChannelMap(stream, swapped, 2);
    SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamInputChannelMap() should succeed");
    for (i = 0; i < 4; ++i) {
        SDL_PutAudioStreamDataNoCopy(stream, repeated.buf, repeated.len, audio_putBufferAgain, &repeated);
    }
    result = SDL_SetAudioStreamInputChannelMap(stream, NULL, 2);
    SDLTest_AssertCheck(result == true, "SDL_SetAudioStreamInputChannelMap() should succeed");
    SDL_zeroa(output);
    result = SDL_GetAudioStreamData(stream, output, 4 * repeated.len);
    SDLTest_AssertCheck(result == 4 * repeated.len, "SDL_GetAudioStreamData() should return %d bytes, got %d", 4 * repeated.len, result);
    for (i = 0; i < 4 * 100 && output[i * 2] == -20000 && output[i * 2 + 1] == 10000; ++i) {
    }
    SDLTest_AssertCheck(i == 4 * 100, "All 400 frames should be swapped, got %d frames before { %d, %d }", i, output[i * 2], output[i * 2 + 1]);
    result = SDL_GetAudioStreamData(stream, output, repeated.len);
    SDLTest_AssertCheck(result == repeated.len, "SDL_GetAudioStreamData() should return %d bytes, got %d", repeated.len, result);
    SDLTest_AssertCheck(output[0] == 10000 && output[1] == -20000, "The data without a channel map should not be swapped, got { %d, %d }", output[0], output[1]);
    SDL_DestroyAudioStream(stream);

    for (i = 0; i < SDL_arraysize(freqs); ++i) {
        const SDL_AudioSpec src_spec = { SDL_AUDIO_S16, 2, freqs[i] };
        const int num_puts = 100;
        const int num_frames = (int)((Sint64)num_puts * (SDL_arraysize(input) / 2) * dst_spec.freq / src_spec.freq);
        const int margin = (src_spec.freq != dst_spec.freq) ? 100 : 0; /* the resampler blends the ends with silence */
        int total = 0;
        int wrong = 0;

        SDLTest_Log("%d packets from %d Hz to %d Hz", num_puts, src_spec.freq, dst_spec.freq);
        audio_startTrackingMemory();
        stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
        if (stream) {
            SDL_SetAudioStreamInputChannelMap(stream, swapped, 2);
            for (j = 0; j < num_puts; ++j) {
                SDL_PutAudioStreamData(stream, input, sizeof(input));
            }
            SDL_FlushAudioStream(stream);
            while ((result = SDL_GetAudioStreamData(stream, output, sizeof(output))) > 0) {
                result /= SDL_AUDIO_FRAMESIZE(dst_spec);
                for (j = 0; j < result; ++j) {
                    const int frame = total + j;
                    if (frame >= margin && frame < num_frames - margin &&
                        (SDL_abs(output[j * 2] - -20000) > 200 || SDL_abs(output[j * 2 + 1] - 10000) > 200)) {
                        if (++wrong == 1) {
                            SDLTest_LogError("Frame %d is { %d, %d }, expected { -20000, 10000 }", frame, output[j * 2], output[j * 2 + 1]);
                        }
                    }
                }
                total += result;
            }
            SDL_DestroyAudioStream(stream);
        }
        audio_stopTrackingMemory();
        SDLTest_AssertCheck(SDL_abs(total - num_frames) <= 1, "The stream should return %d frames, got %d", num_frames, total);
        SDLTest_AssertCheck(wrong == 0, "All frames should be swapped, got %d wrong ones", wrong);
    }

    return TEST_COMPLETED;
}

/* A buffer for SDL_PutAudioStreamDataNoCopy() that stops the playback when it is over */
typedef struct
{
    SDL_AudioStream *stream;
    Sint16 samples[256];
    int completed;
} audio_StopBuffer;

static void SDLCALL audio_clearStreamAndReuseBuffer(void *userdata, const void *buf, int len)
{
    audio_StopBuffer *buffer = (audio_StopBuffer *)userdata;

    ++buffer->completed;
    SDL_memset(buffer->samples, 0x7f, sizeof(buffer->samples));
    SDL_ClearAudioStream(buffer->stream);
}

/**
 * Check that buffers aren't used anymore after their completion callback was called, even if a callback clears the stream
 *
 * \sa SDL_PutAudioStreamDataNoCopy
 * \sa SDL_ClearAudioStream
 */
static int SDLCALL audio_clearFromCompleteCallback(void *arg)
{
    static const int freqs[] = { 48000, 96000 };
    const SDL_AudioSpec src_spec = { SDL_AUDIO_S16, 1, 48000 };
    audio_StopBuffer buffers[3];
    Sint16 output[1200];
    int i, j;

    for (i = 0; i < SDL_arraysize(freqs); ++i) {
        const SDL_AudioSpec dst_spec = { SDL_AUDIO_S16, 1, freqs[i] };
        const int num_frames = 600 * (freqs[i] / src_spec.freq); /* ends in the third buffer */
        SDL_AudioStream *stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
        int max_sample = 0;
        int result;

        SDLTest_AssertCheck(stream != NULL, "Create a stream from %d Hz to %d Hz", src_spec.freq, dst_spec.freq);
        if (!stream) {
            return TEST_ABORTED;
        }

        SDL_zeroa(buffers);
        for (j = 0; j < SDL_arraysize(buffers); ++j) {
            int k;
            for (k = 0; k < SDL_arraysize(buffers[j].samples); ++k) {
                buffers[j].samples[k] = 1000;
            }
            buffers[j].stream = stream;
            SDL_PutAudioStreamDataNoCopy(stream, buffers[j].samples, sizeof(buffers[j].samples), audio_clearStreamAndReuseBuffer, &buffers[j]);
        }

        SDL_zeroa(output);
        result = SDL_GetAudioStreamData(stream, output, num_frames * sizeof(*output));
        SDLTest_AssertCheck(result == num_frames * (int)sizeof(*output), "SDL_GetAudioStreamData() should return %d bytes, got %d", num_frames * (int)sizeof(*output), result);
        for (j = 0; j < num_frames; ++j) {
            max_sample = SDL_max(max_sample, output[j]);
        }
        SDLTest_AssertCheck(max_sample >= 1000 && max_sample < 1200, "The output should be the original data with a maximum of about 1000, got %d", max_sample);
        for (j = 0; j < SDL_arraysize(buffers); ++j) {
            SDLTest_AssertCheck(buffers[j].completed == 1, "The callback of buffer %d should be called once, got %d", j, buffers[j].completed);
        }
        result = SDL_GetAudioStreamQueued(stream);
        SDLTest_AssertCheck(result == 0, "The stream should be empty, got %d queued bytes", result);

        SDL_DestroyAudioStream(stream);
    }

    return TEST_COMPLETED;
}

/* A buffer that is filled with new data and queued again whenever it was played */
typedef struct
{
    SDL_AudioStream *stream;
    Sint16 samples[256];
    int puts;
    int completed;
} audio_StreamingBuffer;

static void SDLCALL audio_refillAndPutBuffer(void *userdata, const void *buf, int len)
{
    audio_StreamingBuffer *buffer = (audio_StreamingBuffer *)userdata;

    if (buf) {
        ++buffer->completed;
    }
    if (buffer->puts < 4) {
        int i;
        ++buffer->puts;
        for (i = 0; i < SDL_arraysize(buffer->samples); ++i) {
            buffer->samples[i] = (Sint16)(buffer->puts * 1000);
        }
        SDL_PutAudioStreamDataNoCopy(buffer->stream, buffer->samples, sizeof(buffer->samples), audio_refillAndPutBuffer, buffer);
        SDL_FlushAudioStream(buffer->stream);
    }
}

/**
 * Check that a completion callback can put the next sound into an empty stream
 *
 * \sa SDL_PutAudioStreamDataNoCopy
 * \sa SDL_FlushAudioStream
 */
static int SDLCALL audio_putFromCompleteCallback(void *arg)
{
    static const int freqs[] = { 8000, 16000 };
    const SDL_AudioSpec src_spec = { SDL_AUDIO_S16, 1, 8000 };
    int i, j;

    for (i = 0; i < SDL_arraysize(freqs); ++i) {
        const SDL_AudioSpec dst_spec = { SDL_AUDIO_S16, 1, freqs[i] };
        const int num_frames = 256 * (freqs[i] / src_spec.freq);
        const int len = num_frames * SDL_AUDIO_FRAMESIZE(dst_spec);
        Sint16 output[512];
        audio_StreamingBuffer buffer;
        int result;

        SDL_zero(buffer);
        buffer.stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
        SDLTest_AssertCheck(buffer.stream != NULL, "Create a stream from %d Hz to %d Hz", src_spec.freq, dst_spec.freq);
        if (!buffer.stream) {
            return TEST_ABORTED;
        }

        audio_refillAndPutBuffer(&buffer, NULL, 0);
        for (j = 1; j <= 4; ++j) {
            SDL_zeroa(output);
            result = SDL_GetAudioStreamData(buffer.stream, output, len);
            SDLTest_AssertCheck(result == len, "Read #%d should return %d bytes, got %d", j, len, result);
            SDLTest_AssertCheck(SDL_abs(output[num_frames / 2] - j * 1000) <= 2, "Read #%d should return sample %d, got %d", j, j * 1000, output[num_frames / 2]);
        }
        result = SDL_GetAudioStreamData(buffer.stream, output, len);
        SDLTest_AssertCheck(result == 0, "The stream should be empty after that, got %d bytes", result);

        SDL_DestroyAudioStream(buffer.stream);
        SDLTest_AssertCheck(buffer.completed == 4, "The callback should be called for each of the 4 puts, got %d calls", buffer.completed);
    }

    return TEST_COMPLETED;
}

typedef struct
{
    SDL_AudioStream *stream;
    int completed;
    int queued[2];
    int available[2];
} audio_StreamQueries;

static void SDLCALL audio_queryStream(void *userdata, const void *buf, int len)
{
    audio_StreamQueries *queries = (audio_StreamQueries *)userdata;

    if (queries->completed < SDL_arraysize(queries->queued)) {
        queries->queued[queries->completed] = SDL_GetAudioStreamQueued(queries->stream);
        queries->available[queries->completed] = SDL_GetAudioStreamAvailable(queries->stream);
    }
    ++queries->completed;
}

/**
 * Check that a completion callback can ask for the amount of data in the stream when the end of a sound was dropped
 *
 * \sa SDL_PutAudioStreamDataNoCopy
 * \sa SDL_GetAudioStreamQueued
 * \sa SDL_GetAudioStreamAvailable
 */
static int SDLCALL audio_queryFromCompleteCallback(void *arg)
{
    const SDL_AudioSpec src_spec = { SDL_AUDIO_S16, 1, 48000 };
    const SDL_AudioSpec dst_spec = { SDL_AUDIO_S16, 1, 8000 };
    static const Sint16 input[600];
    Sint16 output[200];
    audio_StreamQueries queries;
    int i, result;

    SDL_zero(queries);
    queries.stream = SDL_CreateAudioStream(&src_spec, &dst_spec);
    SDLTest_AssertCheck(queries.stream != NULL, "SDL_CreateAudioStream() should succeed");
    if (!queries.stream) {
        return TEST_ABORTED;
    }

    /* The last of the 17 output frames is made of input frame 96, so some frames of both buffers are never read. */
    SDL_PutAudioStreamDataNoCopy(queries.stream, input, 100 * sizeof(*input), audio_queryStream, &queries);
    SDL_PutAudioStreamDataNoCopy(queries.stream, input, 2 * sizeof(*input), audio_queryStream, &queries);
    SDL_FlushAudioStream(queries.stream);
    SDL_PutAudioStreamData(queries.stream, input, 600 * sizeof(*input));
    SDL_FlushAudioStream(queries.stream);

    result = SDL_GetAudioStreamData(queries.stream, output, sizeof(output));
    SDLTest_AssertCheck(result == (17 + 100) * (int)sizeof(*output), "SDL_GetAudioStreamData() should return %d bytes, got %d", (17 + 100) * (int)sizeof(*output), result);
    SDLTest_AssertCheck(queries.completed == 2, "The callback should be called for both buffers, got %d calls", queries.completed);
    for (i = 0; i < SDL_arraysize(queries.queued); ++i) {
        SDLTest_AssertCheck(queries.queued[i] == 600 * (int)sizeof(*input), "Callback #%d should see the %d queued bytes of the next sound, got %d", i, 600 * (int)sizeof(*input), queries.queued[i]);
        SDLTest_AssertCheck(queries.available[i] == 100 * (int)sizeof(*output), "Callback #%d should see the %d available bytes of the next sound, got %d", i, 100 * (int)sizeof(*output), queries.available[i]);
    }

    SDL_DestroyAudioStream(queries.stream);

    return TEST_COMPLETED;
}

/**
 * Check that the input channel map is applied to all the data of a stream that resamples
 *
 * \sa SDL_SetAudioStreamInputChannelMap
 */
static int SDLCALL audio_inputChannelMapResample(void *arg)
{
    static const SDL_AudioFormat formats[] = { SDL_AUDIO_F32, SDL_AUDIO_S16 };
    static const int freqs[] = { 44100, 48000, 96000 };
    static const int maps[][2] = { { 1, 0 }, { 0, -1 }, { 1, 1 } };
    const SDL_AudioSpec float_spec = { SDL_AUDIO_F32, 2, 48000 };
    const int num_frames = 4800;
    float *input, *mapped;
    int i, j, k;

    input = (float *)SDL_malloc(num_frames * 2 * sizeof(*input));
    mapped = (float *)SDL_malloc(num_frames * 2 * sizeof(*mapped));
    SDLTest_AssertCheck(input != NULL && mapped != NULL, "Allocate the input");
    if (!input || !mapped) {
        SDL_free(input);
        SDL_free(mapped);
        return TEST_ABORTED;
    }

    for (i = 0; i < num_frames; ++i) {
        input[i * 2] = 0.5f * SDL_sinf((float)i * 0.01f);
        input[i * 2 + 1] = -0.25f;
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        for (j = 0; j < SDL_arraysize(freqs); ++j) {
            for (k = 0; k < SDL_arraysize(maps); ++k) {
                const SDL_AudioSpec src_spec = { formats[i], 2, 48000 };
                const SDL_AudioSpec dst_spec = { SDL_AUDIO_F32, 2, freqs[j] };
                SDL_AudioStream *stream = SDL_CreateAudioStream(&float_spec, &dst_spec);
                SDL_AudioStream *reference = SDL_CreateAudioStream(&float_spec, &dst_spec);
                Uint8 *converted = NULL;
                int converted_len = 0;
                int total = 0;
                int wrong = 0;
                int frame;
                bool result;

                SDLTest_AssertCheck(stream != NULL && reference != NULL, "Create %s streams to %d Hz", SDL_GetAudioFormatName(formats[i]), freqs[j]);

                /* do by hand what the documentation says about the map */
                for (frame = 0; frame < num_frames; ++frame) {
                    mapped[frame * 2] = (maps[k][0] < 0) ? 0.0f : input[frame * 2 + maps[k][0]];
                    mapped[frame * 2 + 1] = (maps[k][1] < 0) ? 0.0f : input[frame * 2 + maps[k][1]];
                }
                SDL_PutAudioStreamData(reference, mapped, num_frames * 2 * sizeof(*mapped));
                SDL_FlushAudioStream(reference);

                result = SDL_ConvertAudioSamples(&float_spec, (const Uint8 *)input, num_frames * 2 * sizeof(*input), &src_spec, &converted, &converted_len);
                SDLTest_AssertCheck(result == true, "SDL_ConvertAudioSamples() should succeed");
                SDL_SetAudioStreamFormat(stream, &src_spec, NULL);
                result = SDL_SetAudioStreamInputChannelMap(stream, maps[k], 2);
                SDLTest_AssertCheck(result == true, "Set the input channel map { %d, %d }", maps[k][0], maps[k][1]);
                SDL_PutAudioStreamData(stream, converted, converted_len);
                SDL_FlushAudioStream(stream);

                for (;;) {
                    float output[441 * 2];
                    float expected[441 * 2];
                    const int len = SDL_GetAudioStreamData(stream, output, sizeof(output));
                    const int expected_len = SDL_GetAudioStreamData(reference, expected, sizeof(expected));
                    int n;

                    if (len != expected_len) {
                        SDLTest_AssertCheck(len == expected_len, "Expected %d bytes, got %d", expected_len, len);
                        break;
                    } else if (len <= 0) {
                        break;
                    }
                    for (n = 0; n < len / (int)SDL_AUDIO_FRAMESIZE(dst_spec); ++n) {
                        if (SDL_fabsf(output[n * 2] - expected[n * 2]) > 0.001f || SDL_fabsf(output[n * 2 + 1] - expected[n * 2 + 1]) > 0.001f) {
                            if (++wrong == 1) {
                                SDLTest_LogError("Frame %d is { %f, %f }, expected { %f, %f }", total + n, output[n * 2], output[n * 2 + 1], expected[n * 2], expected[n * 2 + 1]);
                            }
                        }
                    }
                    total += n;
                }
                SDLTest_AssertCheck(total == num_frames * (freqs[j] / 100) / (float_spec.freq / 100), "The stream should return %d frames, got %d", num_frames * (freqs[j] / 100) / (float_spec.freq / 100), total);
                SDLTest_AssertCheck(wrong == 0, "All frames should be mapped, got %d wrong ones", wrong);

                SDL_free(converted);
                SDL_DestroyAudioStream(stream);
                SDL_DestroyAudioStream(reference);
            }
        }
    }

    SDL_free(input);
    SDL_free(mapped);

    return TEST_COMPLETED;
}

static void SDLCALL audio_countCompletedBuffer(void *userdata, const void *buf, int len)
{
    ++*(int *)userdata;
}

/* Reads everything from two streams and compares it. */
static void audio_compareStreams(SDL_AudioStream *stream, SDL_AudioStream *reference, const char *what)
{
    float output[128];
    float expected[128];
    int total = 0;
    int i;

    for (;;) {
        const int len = SDL_GetAudioStreamData(stream, output, sizeof(output));
        const int expected_len = SDL_GetAudioStreamData(reference, expected, sizeof(expected));

        SDLTest_AssertCheck(len == expected_len, "%s: expected %d bytes, got %d", what, expected_len, len);
        if (len != expected_len || len <= 0) {
            break;
        }
        for (i = 0; i < len / (int)sizeof(*output); ++i) {
            if (output[i] != expected[i]) {
                SDLTest_AssertCheck(output[i] == expected[i], "%s: sample %d should be %f, got %f", what, total + i, expected[i], output[i]);
                return;
            }
        }
        total += i;
    }
    SDLTest_AssertCheck(total > 0, "%s: compared %d samples", what, total);
}

/**
 * Check that a buffer isn't used anymore after all of it was read from the stream
 *
 * \sa SDL_PutAudioStreamDataNoCopy
 */
static int SDLCALL audio_readWholeNoCopyBuffer(void *arg)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, 1, 48000 };
    SDL_AudioStream *stream, *reference;
    float first[256], second[256];
    float output[1024];
    int completed;
    int i, result;

    stream = SDL_CreateAudioStream(&spec, &spec);
    SDLTest_AssertCheck(stream != NULL, "SDL_CreateAudioStream() should succeed");
    if (!stream) {
        return TEST_ABORTED;
    }

    SDLTest_Log("With a callback");
    for (i = 0; i < SDL_arraysize(second); ++i) {
        second[i] = 0.25f;
    }
    for (i = 0; i < 4; ++i) {
        const bool flush_before = (i & 1) ? true : false;
        const bool flush_after = (i & 2) ? true : false;
        int j;

        for (j = 0; j < SDL_arraysize(first); ++j) {
            first[j] = 0.5f;
        }
        completed = 0;
        SDL_PutAudioStreamDataNoCopy(stream, first, sizeof(first), audio_countCompletedBuffer, &completed);
        if (flush_before) {
            SDL_FlushAudioStream(stream);
        }
        result = SDL_GetAudioStreamData(stream, output, sizeof(first) - sizeof(float));
        SDLTest_AssertCheck(result == sizeof(first) - sizeof(float), "Reading all but one frame should return %d bytes, got %d", (int)(sizeof(first) - sizeof(float)), result);
        SDLTest_AssertCheck(completed == 0, "The callback should not be called yet, got %d calls", completed);
        result = SDL_GetAudioStreamData(stream, output, sizeof(float));
        SDLTest_AssertCheck(result == sizeof(float) && output[0] == 0.5f, "The last frame should be 0.5, got %d bytes and %f", result, output[0]);
        result = SDL_GetAudioStreamQueued(stream);
        SDLTest_AssertCheck(result == 0, "The stream should be empty, got %d bytes", result);
        SDLTest_AssertCheck(completed == 1, "The callback should be called once after the last frame was read, got %d calls", completed);
        if (flush_after) {
            SDL_FlushAudioStream(stream);
        }

        SDL_PutAudioStreamData(stream, second, sizeof(second));
        for (j = 0; j < SDL_arraysize(first) && first[j] == 0.5f; ++j) {
        }
        SDLTest_AssertCheck(j == SDL_arraysize(first), "More data should not change the buffer");
        SDL_zeroa(output);
        result = SDL_GetAudioStreamData(stream, output, sizeof(output));
        SDLTest_AssertCheck(result == sizeof(second), "Reading more data should return %d bytes, got %d", (int)sizeof(second), result);
        SDLTest_AssertCheck(output[0] == 0.25f && output[SDL_arraysize(second) - 1] == 0.25f, "It should be 0.25, got %f and %f", output[0], output[SDL_arraysize(second) - 1]);
        SDLTest_AssertCheck(completed == 1, "The callback should not be called again, got %d calls", completed);
    }
    SDL_DestroyAudioStream(stream);
    SDLTest_AssertCheck(completed == 1, "Destroying the stream should not call the callback again, got %d calls", completed);

    /* An app without a callback can only tell from the amount of data that the buffer is free. The resampler looks back at
       samples that were read before, so compare with a stream that has its own copy of them. */
    for (i = 0; i < 2; ++i) {
        const bool resample_first = (i == 1);
        const char *what = resample_first ? "Resampling both buffers" : "Resampling the second buffer";
        const int len = (int)sizeof(first) * (resample_first ? 2 : 1);
        int j;

        stream = SDL_CreateAudioStream(&spec, &spec);
        reference = SDL_CreateAudioStream(&spec, &spec);
        SDLTest_AssertCheck(stream != NULL && reference != NULL, "SDL_CreateAudioStream() should succeed");

        for (j = 0; j < SDL_arraysize(first); ++j) {
            first[j] = SDL_sinf((float)j * 0.1f);
            second[j] = SDL_cosf((float)j * 0.1f);
        }
        SDL_PutAudioStreamDataNoCopy(stream, first, sizeof(first), NULL, NULL);
        SDL_PutAudioStreamData(reference, first, sizeof(first));
        if (resample_first) {
            SDL_SetAudioStreamFrequencyRatio(stream, 0.5f);
            SDL_SetAudioStreamFrequencyRatio(reference, 0.5f);
            SDL_PutAudioStreamDataNoCopy(stream, second, sizeof(second), NULL, NULL);
            SDL_PutAudioStreamData(reference, second, sizeof(second));
        }

        result = SDL_GetAudioStreamData(stream, output, len);
        SDLTest_AssertCheck(result == len, "%s: reading the first buffer should return %d bytes, got %d", what, len, result);
        result = SDL_GetAudioStreamData(reference, output, len);
        SDLTest_AssertCheck(result == len, "%s: reading the first buffer should return %d bytes, got %d", what, len, result);
        result = SDL_GetAudioStreamQueued(stream);
        SDLTest_AssertCheck(result == (resample_first ? (int)sizeof(second) : 0), "%s: nothing of the first buffer should be queued, got %d bytes", what, result);

        for (j = 0; j < SDL_arraysize(first); ++j) {
            first[j] = 1000.0f;
        }
        if (!resample_first) {
            SDL_SetAudioStreamFrequencyRatio(stream, 0.5f);
            SDL_SetAudioStreamFrequencyRatio(reference, 0.5f);
            SDL_PutAudioStreamDataNoCopy(stream, second, sizeof(second), NULL, NULL);
            SDL_PutAudioStreamData(reference, second, sizeof(second));
        }
        SDL_FlushAudioStream(stream);
        SDL_FlushAudioStream(reference);
        audio_compareStreams(stream, reference, what);

        SDL_DestroyAudioStream(stream);
        SDL_DestroyAudioStream(reference);
    }

    return TEST_COMPLETED;
}

/**
 * Check that converted data can be read into a buffer that isn't aligned to the size of a sample
 *
 * \sa SDL_GetAudioStreamData
 */
static int SDLCALL audio_convertToUnalignedBuffer(void *arg)
{
    static const SDL_AudioFormat formats[] = {
        SDL_AUDIO_S8, SDL_AUDIO_U8,
        SDL_AUDIO_S16LE, SDL_AUDIO_S16BE,
        SDL_AUDIO_S32LE, SDL_AUDIO_S32BE,
        SDL_AUDIO_F32LE, SDL_AUDIO_F32BE
    };
    const SDL_AudioSpec float_spec = { SDL_AUDIO_F32, 1, 48000 };
    float input[600];
    float expected[SDL_arraysize(input)];
    float buffer[SDL_arraysize(input) + 16];
    int i, j, k, offset;

    for (i = 0; i < SDL_arraysize(input); ++i) {
        input[i] = 0.9f * SDL_sinf((float)i * 0.05f);
    }

    for (i = 0; i < SDL_arraysize(formats); ++i) {
        const SDL_AudioSpec src_spec = { formats[i], 1, 48000 };
        Uint8 *src = NULL;
        int src_len = 0;
        const bool converted = SDL_ConvertAudioSamples(&float_spec, (const Uint8 *)input, sizeof(input), &src_spec, &src, &src_len);

        SDLTest_AssertCheck(converted == true, "Convert the input to %s", SDL_GetAudioFormatName(formats[i]));
        if (!converted) {
            return TEST_ABORTED;
        }

        for (j = 0; j < SDL_arraysize(formats); ++j) {
            const SDL_AudioSpec dst_spec = { formats[j], 1, 48000 };
            const int len = (int)SDL_arraysize(input) * SDL_AUDIO_BYTESIZE(formats[j]);
            SDL_AudioStream *stream = SDL_CreateAudioStream(&src_spec, &dst_spec);

            SDLTest_AssertCheck(stream != NULL, "Create a stream from %s to %s", SDL_GetAudioFormatName(formats[i]), SDL_GetAudioFormatName(formats[j]));
            if (!stream) {
                SDL_free(src);
                return TEST_ABORTED;
            }

            for (offset = 0; offset < (int)SDL_AUDIO_BYTESIZE(formats[j]); ++offset) {
                Uint8 *output = (Uint8 *)buffer + 16 + offset;
                int result;
                int damaged = 0;

                SDL_memset(buffer, 0xA5, sizeof(buffer));
                SDL_PutAudioStreamData(stream, src, src_len);
                result = SDL_GetAudioStreamData(stream, output, len);
                SDLTest_AssertCheck(result == len, "Reading to offset %d should return %d bytes, got %d", offset, len, result);

                if (offset == 0) {
                    SDL_memcpy(expected, output, len);
                } else {
                    SDLTest_AssertCheck(SDL_memcmp(output, expected, len) == 0, "The data at offset %d should be the same as at offset 0", offset);
                }
                for (k = 0; k < (int)sizeof(buffer); ++k) {
                    if ((k < 16 + offset || k >= 16 + offset + len) && ((const Uint8 *)buffer)[k] != 0xA5) {
                        ++damaged;
                    }
                }
                SDLTest_AssertCheck(damaged == 0, "Nothing should be written outside of the output, got %d bytes", damaged);
            }
            SDL_DestroyAudioStream(stream);
        }
        SDL_free(src);
    }

    return TEST_COMPLETED;
}

#define WAVE_FORMAT_MS_ADPCM 0x0002

/* The contents of a WAVE file */
typedef struct
{
    Uint16 format;
    Uint16 channels;
    Uint16 block_align;
    Uint16 bits;
    const Uint16 *extension; /* the fields behind the extension size in the fmt chunk */
    int num_extension;
    int fact; /* the number of sample frames in the fact chunk, or 0 for no fact chunk */
    const void *data;
    int data_len;
    int declared_len; /* the size of the data chunk if it isn't data_len, or 0 */
} audio_Wave;

/* Writes a WAVE file into memory and goes back to its start. */
static SDL_IOStream *audio_openWave(const audio_Wave *wave)
{
    const Uint32 fmt_len = 16 + (wave->num_extension ? 2 + wave->num_extension * 2 : 0);
    const Uint32 fact_len = wave->fact ? 4 : 0;
    const Uint32 data_len = wave->declared_len ? wave->declared_len : wave->data_len;
    SDL_IOStream *io = SDL_IOFromDynamicMem();
    int i;

    SDL_WriteIO(io, "RIFF", 4);
    SDL_WriteU32LE(io, 4 + (8 + fmt_len) + (fact_len ? 8 + fact_len : 0) + (8 + data_len));
    SDL_WriteIO(io, "WAVE", 4);

    SDL_WriteIO(io, "fmt ", 4);
    SDL_WriteU32LE(io, fmt_len);
    SDL_WriteU16LE(io, wave->format);
    SDL_WriteU16LE(io, wave->channels);
    SDL_WriteU32LE(io, 22050);
    SDL_WriteU32LE(io, 22050 * wave->block_align);
    SDL_WriteU16LE(io, wave->block_align);
    SDL_WriteU16LE(io, wave->bits);
    if (wave->num_extension) {
        SDL_WriteU16LE(io, (Uint16)(wave->num_extension * 2));
        for (i = 0; i < wave->num_extension; ++i) {
            SDL_WriteU16LE(io, wave->extension[i]);
        }
    }

    if (wave->fact) {
        SDL_WriteIO(io, "fact", 4);
        SDL_WriteU32LE(io, fact_len);
        SDL_WriteU32LE(io, wave->fact);
    }

    SDL_WriteIO(io, "data", 4);
    SDL_WriteU32LE(io, data_len);
    SDL_WriteIO(io, wave->data, wave->data_len);

    SDL_SeekIO(io, 0, SDL_IO_SEEK_SET);
    return io;
}

/* Fills a buffer with bytes that look random but are always the same. */
static void audio_fillNoise(Uint8 *data, int len)
{
    Uint32 state = 12345;
    int i;

    for (i = 0; i < len; ++i) {
        state = state * 1103515245u + 12345u;
        data[i] = (Uint8)(state >> 16);
    }
}

/* Lets the fact chunk limit the sound to each possible length, and checks that the start of the whole sound is loaded. */
static void audio_checkWaveFactLengths(const audio_Wave *whole, int expected_frames)
{
    audio_Wave wave = *whole;
    SDL_AudioSpec spec;
    Uint8 *expected = NULL;
    Uint32 expected_len = 0;
    int wrong = 0;
    bool result;

    result = SDL_LoadWAV_IO(audio_openWave(whole), true, &spec, &expected, &expected_len);
    SDLTest_AssertCheck(result == true, "Load the whole file with %d channels: %s", whole->channels, result ? "ok" : SDL_GetError());
    SDLTest_AssertCheck(expected_len == expected_frames * whole->channels * sizeof(Sint16), "It should have %d frames, got %d bytes", expected_frames, (int)expected_len);
    if (!result) {
        return;
    }

    SDL_SetHint(SDL_HINT_WAVE_FACT_CHUNK, "truncate");
    for (wave.fact = 1; wave.fact <= expected_frames + 1; ++wave.fact) {
        const Uint32 len = (Uint32)(SDL_min(wave.fact, expected_frames) * whole->channels * sizeof(Sint16));
        Uint8 *output = NULL;
        Uint32 output_len = 0;
        bool intact;

        audio_startTrackingMemory();
        result = SDL_LoadWAV_IO(audio_openWave(&wave), true, &spec, &output, &output_len);
        intact = audio_stopTrackingMemory();
        if (!result || !intact || output_len != len || SDL_memcmp(output, expected, len) != 0) {
            if (++wrong == 1) {
                SDLTest_LogError("Loading %d frames: result %d, %d bytes instead of %d, %s, %s", wave.fact, result, (int)output_len, (int)len,
                                 intact ? "memory ok" : "written behind a memory block",
                                 (output_len == len && SDL_memcmp(output, expected, len) == 0) ? "data ok" : "wrong data");
            }
        }
        SDL_free(output);
    }
    SDL_ResetHint(SDL_HINT_WAVE_FACT_CHUNK);
    SDLTest_AssertCheck(wrong == 0, "All lengths of the fact chunk should load the start of the sound, got %d wrong ones", wrong);

    SDL_free(expected);
}

/* wSamplesPerBlock (0 for the maximum), wNumCoef and the 7 coefficient pairs that all files have */
static const Uint16 audio_ms_adpcm_extension[] = {
    0, 7,
    256, 0, 512, (Uint16)-256, 0, 0, 192, 64, 240, 0, 460, (Uint16)-208, 392, (Uint16)-232
};

/**
 * Check that MS ADPCM files can be limited to any number of sample frames
 *
 * \sa SDL_LoadWAV_IO
 * \sa SDL_HINT_WAVE_FACT_CHUNK
 */
static int SDLCALL audio_loadMSADPCMFactLength(void *arg)
{
    int channels;

    for (channels = 1; channels <= 2; ++channels) {
        const int block_align = channels * 7 + 32;
        const int block_frames = 2 + 32 * 2 / channels;
        Uint8 data[2 * (2 * 7 + 32)];
        audio_Wave wave;
        int i;

        audio_fillNoise(data, sizeof(data));
        for (i = 0; i < channels; ++i) {
            /* the indices of the coefficients */
            data[i] = (Uint8)(i + 1);
            data[block_align + i] = (Uint8)(i + 3);
        }

        SDL_zero(wave);
        wave.format = WAVE_FORMAT_MS_ADPCM;
        wave.channels = (Uint16)channels;
        wave.block_align = (Uint16)block_align;
        wave.bits = 4;
        wave.extension = audio_ms_adpcm_extension;
        wave.num_extension = SDL_arraysize(audio_ms_adpcm_extension);
        wave.data = data;
        wave.data_len = 2 * block_align;
        audio_checkWaveFactLengths(&wave, 2 * block_frames);
    }

    return TEST_COMPLETED;
}

#define WAVE_FORMAT_IMA_ADPCM 0x0011

/* Makes an IMA ADPCM file with noise in its blocks. Each block has a header of 4 bytes for each channel, and then sub-blocks
   with 4 bytes, which are 8 samples, for each channel. */
static void audio_initIMAADPCM(audio_Wave *wave, int channels, int sub_blocks, const Uint16 *block_frames, Uint8 *data, int data_len)
{
    const int block_align = (1 + sub_blocks) * channels * 4;
    int i, j;

    audio_fillNoise(data, data_len);
    for (i = 0; i < data_len; i += block_align) {
        for (j = i; j < SDL_min(i + channels * 4, data_len - 3); j += 4) {
            data[j + 2] %= 89; /* the index of the step */
            data[j + 3] = 0;   /* reserved */
        }
    }

    SDL_zerop(wave);
    wave->format = WAVE_FORMAT_IMA_ADPCM;
    wave->channels = (Uint16)channels;
    wave->block_align = (Uint16)block_align;
    wave->bits = 4;
    wave->extension = block_frames;
    wave->num_extension = 1;
    wave->data = data;
    wave->data_len = data_len;
}

/* Decodes IMA ADPCM one sample after the other as described in the specification. */
static void audio_decodeIMAADPCM(const audio_Wave *wave, int num_frames, Sint16 *output)
{
    static const Uint16 steps[] = {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
        130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
        1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132,
        7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
    };
    const int channels = wave->channels;
    const int block_frames = wave->extension[0];
    int sample[8], index[8];
    int frame, c;

    for (frame = 0; frame < num_frames; ++frame) {
        const Uint8 *block = (const Uint8 *)wave->data + frame / block_frames * wave->block_align;
        const int i = frame % block_frames - 1;

        for (c = 0; c < channels; ++c) {
            if (i < 0) {
                sample[c] = (Sint16)(block[c * 4] | (block[c * 4 + 1] << 8));
                index[c] = block[c * 4 + 2];
            } else {
                const Uint8 *sub_block = &block[(1 + i / 8) * channels * 4 + c * 4];
                const int nibble = (sub_block[i % 8 / 2] >> (i % 2 * 4)) & 0x0f;
                const int step = steps[index[c]];
                int delta = step / 8;
                if (nibble & 4) {
                    delta += step;
                }
                if (nibble & 2) {
                    delta += step / 2;
                }
                if (nibble & 1) {
                    delta += step / 4;
                }
                sample[c] += (nibble & 8) ? -delta : delta;
                sample[c] = SDL_clamp(sample[c], -32768, 32767);
                index[c] += (nibble & 4) ? (nibble & 3) * 2 + 2 : -1;
                index[c] = SDL_clamp(index[c], 0, 88);
            }
            output[frame * channels + c] = (Sint16)sample[c];
        }
    }
}

/* Loads a WAVE file and checks that it has the expected samples. */
static void audio_checkWave16(const audio_Wave *wave, const Sint16 *expected, int expected_frames, const char *what)
{
    const Uint32 expected_len = (Uint32)(expected_frames * wave->channels * sizeof(*expected));
    SDL_AudioSpec spec;
    Uint8 *output = NULL;
    Uint32 output_len = 0;
    const char *problem = NULL;
    bool intact, result;
    int i;

    audio_startTrackingMemory();
    result = SDL_LoadWAV_IO(audio_openWave(wave), true, &spec, &output, &output_len);
    intact = audio_stopTrackingMemory();
    if (!result) {
        problem = SDL_GetError();
    } else if (!intact) {
        problem = "something was written behind a memory block";
    } else if (output_len != expected_len) {
        problem = "wrong length";
    } else {
        for (i = 0; i < expected_frames * wave->channels && !problem; ++i) {
            const Sint16 sample = ((const Sint16 *)output)[i];
            if (sample != expected[i]) {
                SDLTest_LogError("Frame %d channel %d is %d, expected %d", i / wave->channels, i % wave->channels, sample, expected[i]);
                problem = "wrong samples";
            }
        }
    }
    SDLTest_AssertCheck(!problem, "%s should load as %d bytes, got %d bytes, %s", what, (int)expected_len, (int)output_len, problem ? problem : "ok");
    SDL_free(output);
}

/**
 * Check that IMA ADPCM blocks can end in the middle of a sub-block
 *
 * \sa SDL_LoadWAV_IO
 * \sa SDL_HINT_WAVE_FACT_CHUNK
 */
static int SDLCALL audio_loadIMAADPCMPartialSubBlock(void *arg)
{
    static const Uint16 all_block_frames[] = { 33, 30 };
    const int sub_blocks = 4;
    int channels, i;

    for (channels = 1; channels <= 3; ++channels) {
        for (i = 0; i < SDL_arraysize(all_block_frames); ++i) {
            const Uint16 block_frames = all_block_frames[i];
            Uint8 data[2 * (1 + 4) * 3 * 4];
            Sint16 expected[2 * 33 * 3];
            audio_Wave wave;
            char what[64];

            audio_initIMAADPCM(&wave, channels, sub_blocks, &block_frames, data, 2 * (1 + sub_blocks) * channels * 4);
            audio_decodeIMAADPCM(&wave, 2 * block_frames, expected);
            SDL_snprintf(what, sizeof(what), "A file with %d channels and %d frames per block", channels, block_frames);
            audio_checkWave16(&wave, expected, 2 * block_frames, what);
            audio_checkWaveFactLengths(&wave, 2 * block_frames);
        }
    }

    return TEST_COMPLETED;
}

/* Counts the sample frames at the start of an IMA ADPCM block that have the bytes for all channels. */
static int audio_countIMAADPCMFrames(int channels, int block_frames, int len)
{
    int frames;

    for (frames = 1; frames < block_frames; ++frames) {
        const int i = frames - 1;
        const int last_byte = (1 + i / 8) * channels * 4 + (channels - 1) * 4 + i % 8 / 2;
        if (last_byte >= len) {
            break;
        }
    }
    return frames;
}

/**
 * Check that all complete sample frames of a truncated IMA ADPCM file are loaded if the app wants them
 *
 * \sa SDL_LoadWAV_IO
 * \sa SDL_HINT_WAVE_TRUNCATION
 */
static int SDLCALL audio_loadIMAADPCMDropFrame(void *arg)
{
    static const struct
    {
        int sub_blocks;
        Uint16 block_frames;
    } blocks[] = { { 4, 33 }, { 4, 30 }, { 1, 9 }, { 1, 2 } };
    int channels, i;

    SDL_SetHint(SDL_HINT_WAVE_TRUNCATION, "dropframe");
    for (channels = 1; channels <= 3; ++channels) {
        for (i = 0; i < SDL_arraysize(blocks); ++i) {
            const int block_frames = blocks[i].block_frames;
            const int block_align = (1 + blocks[i].sub_blocks) * channels * 4;
            Uint8 data[2 * (1 + 4) * 3 * 4];
            Sint16 expected[2 * 33 * 3];
            audio_Wave wave;
            int len;

            audio_initIMAADPCM(&wave, channels, blocks[i].sub_blocks, &blocks[i].block_frames, data, 2 * block_align);
            audio_decodeIMAADPCM(&wave, 2 * block_frames, expected);
            for (len = channels * 4; len <= block_align; ++len) {
                const int frames = audio_countIMAADPCMFrames(channels, block_frames, len);
                char what[128];

                SDL_snprintf(what, sizeof(what), "A file with %d channels, %d frames per block and %d of %d bytes in the last block", channels, block_frames, len, block_align);
                wave.data_len = block_align + len;
                audio_checkWave16(&wave, expected, block_frames + frames, what);
            }
        }
    }
    SDL_ResetHint(SDL_HINT_WAVE_TRUNCATION);

    return TEST_COMPLETED;
}

#define WAVE_FORMAT_PCM 0x0001

/**
 * Check that PCM files are loaded correctly if their block alignment is missing or smaller than a sample frame
 *
 * \sa SDL_LoadWAV_IO
 */
static int SDLCALL audio_loadPCMSmallBlockAlign(void *arg)
{
    static const struct
    {
        const char *fact_hint;
        const char *truncation_hint;
        int fact;
        int extra_bytes; /* an incomplete sample frame at the end */
        int expected_frames;
    } modes[] = {
        { NULL, NULL, 0, 0, 20 },
        { NULL, NULL, 0, 1, 20 },
        { "truncate", NULL, 7, 0, 7 },
        { NULL, "strict", 0, 0, 20 },
        { NULL, "strict", 0, 1, -1 }
    };
    Uint8 data[20 * 2 * 4 + 1];
    int bits, channels, block_align, i, j;

    audio_fillNoise(data, sizeof(data));

    for (bits = 8; bits <= 32; bits += 8) {
        for (channels = 1; channels <= 2; ++channels) {
            const int frame_size = channels * bits / 8;
            for (block_align = 0; block_align <= frame_size; ++block_align) {
                if (block_align > 0 && frame_size % block_align != 0) {
                    continue;
                }
                for (i = 0; i < SDL_arraysize(modes); ++i) {
                    const int num_samples = modes[i].expected_frames * channels;
                    Uint8 expected[20 * 2 * 4];
                    int expected_len = 0;
                    audio_Wave wave;
                    SDL_AudioSpec spec;
                    Uint8 *output = NULL;
                    Uint32 output_len = 0;
                    bool result;

                    if (modes[i].extra_bytes && frame_size == 1) {
                        continue;
                    }

                    /* 24-bit samples are returned as the upper bytes of 32-bit samples */
                    for (j = 0; j < num_samples * bits / 8; ++j) {
                        if (bits == 24 && j % 3 == 0) {
                            expected[expected_len++] = 0;
                        }
                        expected[expected_len++] = data[j];
                    }

                    SDL_zero(wave);
                    wave.format = WAVE_FORMAT_PCM;
                    wave.channels = (Uint16)channels;
                    wave.block_align = (Uint16)block_align;
                    wave.bits = (Uint16)bits;
                    wave.fact = modes[i].fact;
                    wave.data = data;
                    wave.data_len = 20 * frame_size + modes[i].extra_bytes;

                    SDL_SetHint(SDL_HINT_WAVE_FACT_CHUNK, modes[i].fact_hint);
                    SDL_SetHint(SDL_HINT_WAVE_TRUNCATION, modes[i].truncation_hint);
                    result = SDL_LoadWAV_IO(audio_openWave(&wave), true, &spec, &output, &output_len);
                    SDL_ResetHint(SDL_HINT_WAVE_FACT_CHUNK);
                    SDL_ResetHint(SDL_HINT_WAVE_TRUNCATION);

                    if (modes[i].expected_frames < 0) {
                        SDLTest_AssertCheck(result == false, "%d bits, %d channels, block alignment %d: an incomplete frame should be an error in strict mode", bits, channels, block_align);
                    } else {
                        SDLTest_AssertCheck(result == true && output_len == (Uint32)expected_len && SDL_memcmp(output, expected, expected_len) == 0,
                                            "%d bits, %d channels, block alignment %d, fact %d: %d bytes should be loaded, got %d", bits, channels, block_align, modes[i].fact, expected_len, (int)output_len);
                    }
                    SDL_free(output);
                }
            }
        }
    }

    return TEST_COMPLETED;
}

/**
 * Check which truncated files are an error
 *
 * \sa SDL_LoadWAV_IO
 * \sa SDL_HINT_WAVE_TRUNCATION
 */
static int SDLCALL audio_loadTruncatedWave(void *arg)
{
    static const struct
    {
        const char *hint;
        bool strict;
    } modes[] = {
        { NULL, false },
        { "dropblock", false },
        { "dropframe", false },
        { "strict", true },
        { "verystrict", true }
    };
    Uint8 data[1000];
    int i, truncated;

    audio_fillNoise(data, sizeof(data));

    for (i = 0; i < SDL_arraysize(modes); ++i) {
        for (truncated = 0; truncated <= 1; ++truncated) {
            const bool expected = !(truncated && modes[i].strict);
            audio_Wave wave;
            SDL_AudioSpec spec;
            Uint8 *output = NULL;
            Uint32 output_len = 0;
            bool result;

            SDL_zero(wave);
            wave.format = WAVE_FORMAT_PCM;
            wave.channels = 2;
            wave.block_align = 4;
            wave.bits = 16;
            wave.data = data;
            wave.data_len = sizeof(data);
            wave.declared_len = truncated ? 2 * (int)sizeof(data) : 0;

            SDL_SetHint(SDL_HINT_WAVE_TRUNCATION, modes[i].hint);
            result = SDL_LoadWAV_IO(audio_openWave(&wave), true, &spec, &output, &output_len);
            SDL_ResetHint(SDL_HINT_WAVE_TRUNCATION);

            SDLTest_AssertCheck(result == expected, "Loading a %s file in mode %s should %s", truncated ? "truncated" : "complete", modes[i].hint ? modes[i].hint : "(default)", expected ? "succeed" : "fail");
            if (expected) {
                SDLTest_AssertCheck(output_len == sizeof(data) && SDL_memcmp(output, data, sizeof(data)) == 0, "All %d bytes of the file should be loaded, got %d", (int)sizeof(data), (int)output_len);
            } else {
                SDLTest_AssertCheck(output == NULL && output_len == 0, "Nothing should be returned, got %d bytes", (int)output_len);
            }
            SDL_free(output);
        }
    }

    return TEST_COMPLETED;
}

/**
 * Check that a truncated IMA ADPCM file can end in the header of a block
 *
 * \sa SDL_LoadWAV_IO
 * \sa SDL_HINT_WAVE_TRUNCATION
 */
static int SDLCALL audio_loadIMAADPCMDropFrameInHeader(void *arg)
{
    const Uint16 block_frames = 9;
    int channels, missing;

    SDL_SetHint(SDL_HINT_WAVE_TRUNCATION, "dropframe");
    for (channels = 1; channels <= 3; ++channels) {
        for (missing = 0; missing <= 2; ++missing) {
            /* Only the last byte of the header is reserved, so the first sample frame is complete without it. */
            const int frames = block_frames + (missing <= 1 ? 1 : 0);
            const int block_align = 2 * channels * 4;
            Uint8 data[2 * 2 * 3 * 4];
            Sint16 expected[(9 + 1) * 3];
            audio_Wave wave;
            char what[128];

            audio_initIMAADPCM(&wave, channels, 1, &block_frames, data, 2 * block_align);
            audio_decodeIMAADPCM(&wave, frames, expected);
            wave.data_len = block_align + channels * 4 - missing;
            SDL_snprintf(what, sizeof(what), "A file with %d channels and %d missing bytes in the last header", channels, missing);
            audio_checkWave16(&wave, expected, frames, what);
        }
    }
    SDL_ResetHint(SDL_HINT_WAVE_TRUNCATION);

    return TEST_COMPLETED;
}

/**
 * Check that MS ADPCM blocks can only use coefficients that are in the file
 *
 * \sa SDL_LoadWAV_IO
 */
static int SDLCALL audio_loadMSADPCMCoefficientIndex(void *arg)
{
    /* bPredictor, iDelta (16), iSamp1 (1000), iSamp2 (500), and nibbles that don't change the prediction */
    Uint8 data[7 + 8] = { 0, 16, 0, 0xe8, 0x03, 0xf4, 0x01, 0, 0, 0, 0, 0, 0, 0, 0 };
    int index;

    for (index = 5; index <= 8; ++index) {
        /* there are 7 pairs, so the last index is 6 */
        const bool expected = (index < 7);
        audio_Wave wave;
        SDL_AudioSpec spec;
        Uint8 *output = NULL;
        Uint32 output_len = 0;
        bool result;

        data[0] = (Uint8)index;
        SDL_zero(wave);
        wave.format = WAVE_FORMAT_MS_ADPCM;
        wave.channels = 1;
        wave.block_align = sizeof(data);
        wave.bits = 4;
        wave.extension = audio_ms_adpcm_extension;
        wave.num_extension = SDL_arraysize(audio_ms_adpcm_extension);
        wave.data = data;
        wave.data_len = sizeof(data);

        result = SDL_LoadWAV_IO(audio_openWave(&wave), true, &spec, &output, &output_len);
        SDLTest_AssertCheck(result == expected, "Loading a block with coefficient index %d of 7 should %s", index, expected ? "succeed" : "fail");
        if (expected) {
            const int coeff1 = (Sint16)audio_ms_adpcm_extension[2 + index * 2];
            const int coeff2 = (Sint16)audio_ms_adpcm_extension[2 + index * 2 + 1];
            const int sample = (1000 * coeff1 + 500 * coeff2) / 256;
            SDLTest_AssertCheck(output_len == 18 * sizeof(Sint16), "It should have 18 samples, got %d bytes", (int)output_len);
            if (output_len == 18 * sizeof(Sint16)) {
                SDLTest_AssertCheck(((const Sint16 *)output)[2] == sample, "The first sample after the header should be %d, got %d", sample, ((const Sint16 *)output)[2]);
            }
        } else {
            SDLTest_AssertCheck(output == NULL && output_len == 0, "Nothing should be returned, got %d bytes", (int)output_len);
        }
        SDL_free(output);
    }

    return TEST_COMPLETED;
}

/**
 * Check that the prediction of MS ADPCM is limited to 16 bits for all coefficients and samples
 *
 * \sa SDL_LoadWAV_IO
 */
static int SDLCALL audio_loadMSADPCMLargePrediction(void *arg)
{
    static const struct
    {
        Sint16 coeff1, coeff2;
        Sint16 sample1, sample2;
        Sint16 expected; /* (sample1 * coeff1 + sample2 * coeff2) / 256, limited to 16 bits */
    } cases[] = {
        { 256, 0, -32768, -32768, -32768 },
        { -128, -64, 1000, -2000, 0 },
        { -1, 0, 1000, 0, -3 },
        { -32768, 32767, -32768, -32768, 128 },
        { -32768, 0, -32768, -32768, 32767 },
        { -32768, -32768, -32768, -32768, 32767 },
        { -32768, -32768, 32767, 32767, -32768 },
        { 32767, 32767, -32768, -32768, -32768 }
    };
    int i;

    for (i = 0; i < SDL_arraysize(cases); ++i) {
        /* bPredictor, iDelta (16), iSamp1, iSamp2, and one byte with nibbles that don't change the prediction */
        Uint8 data[7 + 1] = { 7, 16, 0 };
        Uint16 extension[2 + 8 * 2];
        audio_Wave wave;
        SDL_AudioSpec spec;
        Uint8 *output = NULL;
        Uint32 output_len = 0;
        bool result;

        data[3] = (Uint8)((Uint16)cases[i].sample1 & 0xff);
        data[4] = (Uint8)((Uint16)cases[i].sample1 >> 8);
        data[5] = (Uint8)((Uint16)cases[i].sample2 & 0xff);
        data[6] = (Uint8)((Uint16)cases[i].sample2 >> 8);

        /* add a pair of coefficients to the ones that all files have */
        SDL_memcpy(extension, audio_ms_adpcm_extension, sizeof(audio_ms_adpcm_extension));
        extension[1] = 8;
        extension[2 + 7 * 2] = (Uint16)cases[i].coeff1;
        extension[2 + 7 * 2 + 1] = (Uint16)cases[i].coeff2;

        SDL_zero(wave);
        wave.format = WAVE_FORMAT_MS_ADPCM;
        wave.channels = 1;
        wave.block_align = sizeof(data);
        wave.bits = 4;
        wave.extension = extension;
        wave.num_extension = SDL_arraysize(extension);
        wave.data = data;
        wave.data_len = sizeof(data);

        result = SDL_LoadWAV_IO(audio_openWave(&wave), true, &spec, &output, &output_len);
        SDLTest_AssertCheck(result == true && output_len == 4 * sizeof(Sint16), "Loading a file with 4 samples should succeed, got %d bytes", (int)output_len);
        if (result && output_len == 4 * sizeof(Sint16)) {
            const int sample = ((const Sint16 *)output)[2];
            SDLTest_AssertCheck(sample == cases[i].expected, "Samples %d and %d with coefficients %d and %d should be followed by %d, got %d",
                                cases[i].sample1, cases[i].sample2, cases[i].coeff1, cases[i].coeff2, cases[i].expected, sample);
        }
        SDL_free(output);
    }

    return TEST_COMPLETED;
}

/**
 * Check that WAVE data without a RIFF header can be anywhere in a stream
 *
 * \sa SDL_LoadWAV_IO
 */
static int SDLCALL audio_loadWaveWithoutRIFF(void *arg)
{
    const int riff_header_size = 8;
    const char junk[] = "This is something else.";
    Uint8 data[2][400];
    audio_Wave waves[2];
    SDL_IOStream *io;
    int with_junk, i;

    audio_fillNoise(data[0], sizeof(data));
    SDL_zeroa(waves);
    for (i = 0; i < SDL_arraysize(waves); ++i) {
        waves[i].format = WAVE_FORMAT_PCM;
        waves[i].channels = (Uint16)(1 + i);
        waves[i].block_align = (Uint16)(2 * (1 + i));
        waves[i].bits = 16;
        waves[i].data = data[i];
        waves[i].data_len = 200 * (1 + i);
    }

    for (with_junk = 0; with_junk <= 1; ++with_junk) {
        io = SDL_IOFromDynamicMem();
        SDLTest_AssertCheck(io != NULL, "SDL_IOFromDynamicMem() should succeed");
        if (!io) {
            return TEST_ABORTED;
        }
        if (with_junk) {
            SDL_WriteIO(io, junk, sizeof(junk));
        }
        for (i = 0; i < SDL_arraysize(waves); ++i) {
            size_t size = 0;
            Uint8 *file = (Uint8 *)SDL_LoadFile_IO(audio_openWave(&waves[i]), &size, true);
            if (file) {
                SDL_WriteIO(io, file + riff_header_size, size - riff_header_size);
                SDL_free(file);
            }
        }

        SDL_SeekIO(io, with_junk ? sizeof(junk) : 0, SDL_IO_SEEK_SET);
        for (i = 0; i < SDL_arraysize(waves); ++i) {
            const int position = (int)SDL_TellIO(io);
            SDL_AudioSpec spec;
            Uint8 *output = NULL;
            Uint32 output_len = 0;
            const bool result = SDL_LoadWAV_IO(io, false, &spec, &output, &output_len);

            SDLTest_AssertCheck(result == true, "Loading sound %d at position %d should succeed: %s", i, position, result ? "ok" : SDL_GetError());
            SDLTest_AssertCheck(spec.channels == waves[i].channels, "It should have %d channels, got %d", waves[i].channels, spec.channels);
            SDLTest_AssertCheck(output_len == (Uint32)waves[i].data_len && SDL_memcmp(output, data[i], output_len) == 0, "It should have the %d bytes of this sound, got %d", waves[i].data_len, (int)output_len);
            SDL_free(output);
        }
        SDL_CloseIO(io);
    }

    return TEST_COMPLETED;
}

/**
 * Check that the number of channels of a WAVE file is reported correctly
 *
 * \sa SDL_LoadWAV_IO
 */
static int SDLCALL audio_loadWaveManyChannels(void *arg)
{
    static const Uint16 all_channels[] = { 1, 8, 255, 256, 258, 1000 };
    const int num_frames = 2;
    Uint8 data[2 * 1000];
    int i;

    audio_fillNoise(data, sizeof(data));

    for (i = 0; i < SDL_arraysize(all_channels); ++i) {
        const int channels = all_channels[i];
        audio_Wave wave;
        SDL_AudioSpec spec;
        Uint8 *output = NULL;
        Uint32 output_len = 0;
        bool result;

        SDL_zero(wave);
        wave.format = WAVE_FORMAT_PCM;
        wave.channels = (Uint16)channels;
        wave.block_align = (Uint16)channels;
        wave.bits = 8;
        wave.data = data;
        wave.data_len = num_frames * channels;

        result = SDL_LoadWAV_IO(audio_openWave(&wave), true, &spec, &output, &output_len);
        SDLTest_AssertCheck(result == true, "Loading a file with %d channels should succeed: %s", channels, result ? "ok" : SDL_GetError());
        SDLTest_AssertCheck(spec.channels == channels, "It should have %d channels, got %d", channels, spec.channels);
        SDLTest_AssertCheck(output_len == (Uint32)(num_frames * channels), "It should have %d bytes, got %d", num_frames * channels, (int)output_len);
        SDL_free(output);
    }

    return TEST_COMPLETED;
}

/**
 * Check that a stream that owns its device can't be unbound, and still closes the device when it is destroyed
 *
 * \sa SDL_OpenAudioDeviceStream
 * \sa SDL_UnbindAudioStream
 */
static int SDLCALL audio_unbindDeviceStream(void *arg)
{
    static const SDL_AudioDeviceID devices[] = { SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING };
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    int i;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        const char *type = (devices[i] == SDL_AUDIO_DEVICE_DEFAULT_RECORDING) ? "recording" : "playback";
        SDL_AudioStream *streams[2] = { NULL, NULL };
        SDL_AudioDeviceID owned, opened, bound;
        float gain;

        streams[0] = SDL_OpenAudioDeviceStream(devices[i], &spec, NULL, NULL);
        SDLTest_AssertCheck(streams[0] != NULL, "Open a %s device with a stream: %s", type, streams[0] ? "ok" : SDL_GetError());
        owned = SDL_GetAudioStreamDevice(streams[0]);
        SDLTest_AssertCheck(owned != 0, "The stream should be bound to a device");

        opened = SDL_OpenAudioDevice(devices[i], &spec);
        streams[1] = SDL_CreateAudioStream(&spec, &spec);
        SDLTest_AssertCheck(SDL_BindAudioStream(opened, streams[1]), "Bind another stream to its own device");

        SDL_UnbindAudioStreams(streams, SDL_arraysize(streams));
        SDLTest_AssertPass("Call to SDL_UnbindAudioStreams()");
        bound = SDL_GetAudioStreamDevice(streams[0]);
        SDLTest_AssertCheck(bound == owned, "The stream that owns its device should still be bound to %" SDL_PRIu32 ", got %" SDL_PRIu32, owned, bound);
        bound = SDL_GetAudioStreamDevice(streams[1]);
        SDLTest_AssertCheck(bound == 0, "The other stream shouldn't be bound anymore, got %" SDL_PRIu32, bound);

        SDL_DestroyAudioStream(streams[0]);
        gain = SDL_GetAudioDeviceGain(owned);
        SDLTest_AssertCheck(gain == -1.0f, "The device should be closed together with its stream, SDL_GetAudioDeviceGain() should return -1, got %f", gain);
        gain = SDL_GetAudioDeviceGain(opened);
        SDLTest_AssertCheck(gain == 1.0f, "The other device should still be open, SDL_GetAudioDeviceGain() should return 1, got %f", gain);

        SDL_DestroyAudioStream(streams[1]);
        SDL_CloseAudioDevice(owned);  /* in case that it is still open, so its thread stops */
        SDL_CloseAudioDevice(opened);
    }

    return TEST_COMPLETED;
}

typedef struct
{
    SDL_AudioDeviceID device; /* the callback closes this, unless it is 0 */
    SDL_AtomicInt num_calls;
    SDL_Semaphore *called;
} audio_DeviceCallbackTest;

static void SDLCALL audio_closeDeviceOnCall(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    audio_DeviceCallbackTest *test = (audio_DeviceCallbackTest *)userdata;

    SDL_AddAtomicInt(&test->num_calls, 1);
    if (test->device) {
        SDL_CloseAudioDevice(test->device);
    }
    SDL_SignalSemaphore(test->called);
}

/**
 * Close a device in the callback of its stream
 *
 * \sa SDL_CloseAudioDevice
 * \sa SDL_SetAudioStreamGetCallback
 * \sa SDL_SetAudioStreamPutCallback
 */
static int SDLCALL audio_closeDeviceInCallback(void *arg)
{
    static const SDL_AudioDeviceID devices[] = { SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING };
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 48000 };
    int i;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(devices) * 2; ++i) {
        const SDL_AudioDeviceID devid = devices[i % SDL_arraysize(devices)];
        const bool quit = (i >= SDL_arraysize(devices)); /* right after the callback */
        audio_DeviceCallbackTest test;
        SDL_AudioDeviceID device;
        SDL_AudioStream *stream;
        bool result;
        int num_calls;

        SDLTest_Log("%s, %s", (devid == SDL_AUDIO_DEVICE_DEFAULT_RECORDING) ? "Recording" : "Playback", quit ? "then quit" : "then open the device again");
        SDL_zero(test);
        test.called = SDL_CreateSemaphore(0);
        test.device = SDL_OpenAudioDevice(devid, &spec);
        SDLTest_AssertCheck(test.device != 0, "Open a device: %s", test.device ? "ok" : SDL_GetError());
        stream = SDL_CreateAudioStream(&spec, &spec);
        if (devid == SDL_AUDIO_DEVICE_DEFAULT_RECORDING) {
            SDL_SetAudioStreamPutCallback(stream, audio_closeDeviceOnCall, &test);
        } else {
            SDL_SetAudioStreamGetCallback(stream, audio_closeDeviceOnCall, &test);
        }
        result = SDL_BindAudioStream(test.device, stream);
        SDLTest_AssertCheck(result == true, "Bind a stream: %s", result ? "ok" : SDL_GetError());

        result = SDL_WaitSemaphoreTimeout(test.called, 5000);
        SDLTest_AssertCheck(result == true, "The callback should close the device");

        if (quit) {
            while (SDL_WasInit(SDL_INIT_AUDIO)) {
                SDL_QuitSubSystem(SDL_INIT_AUDIO); /* this also destroys the stream */
            }
            SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_AUDIO)");
            result = SDL_InitSubSystem(SDL_INIT_AUDIO);
            SDLTest_AssertCheck(result == true, "SDL_InitSubSystem(SDL_INIT_AUDIO) should succeed");
        } else {
            device = SDL_GetAudioStreamDevice(stream);
            SDLTest_AssertCheck(device == 0, "The stream should not be bound anymore, got %" SDL_PRIu32, device);
            result = SDL_ResumeAudioDevice(test.device);
            SDLTest_AssertCheck(result == false, "The device should be closed");
            SDL_Delay(100);
            num_calls = SDL_GetAtomicInt(&test.num_calls);
            SDLTest_AssertCheck(num_calls == 1, "The callback should be called once, got %d", num_calls);

            test.device = 0;
            device = SDL_OpenAudioDevice(devid, &spec);
            SDLTest_AssertCheck(device != 0, "Open the device again: %s", device ? "ok" : SDL_GetError());
            result = SDL_BindAudioStream(device, stream);
            SDLTest_AssertCheck(result == true, "Bind the stream again: %s", result ? "ok" : SDL_GetError());
            result = SDL_WaitSemaphoreTimeout(test.called, 5000) && SDL_WaitSemaphoreTimeout(test.called, 5000);
            SDLTest_AssertCheck(result == true, "The callback should be called again");
            SDL_CloseAudioDevice(device);
            SDL_DestroyAudioStream(stream);
        }
        SDL_DestroySemaphore(test.called);
    }

    return TEST_COMPLETED;
}

typedef struct
{
    audio_DeviceCallbackTest first; /* its callback opens the second device */
    audio_DeviceCallbackTest second;
    SDL_AudioDeviceID devid;
    SDL_AudioDeviceID device;
    SDL_AudioStream *stream;
} audio_OpenInCallbackTest;

static void SDLCALL audio_openDeviceOnCall(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, 96000 };
    audio_OpenInCallbackTest *test = (audio_OpenInCallbackTest *)userdata;

    if (SDL_AddAtomicInt(&test->first.num_calls, 1) == 0) {
        test->device = SDL_OpenAudioDevice(test->devid, &spec);
        SDL_BindAudioStream(test->device, test->stream);
    }
    SDL_SignalSemaphore(test->first.called);
}

/**
 * Open a device with a better format in a callback of the same device
 *
 * \sa SDL_OpenAudioDevice
 * \sa SDL_SetAudioStreamGetCallback
 * \sa SDL_SetAudioStreamPutCallback
 */
static int SDLCALL audio_openDeviceInCallback(void *arg)
{
    static const SDL_AudioDeviceID devices[] = { SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, SDL_AUDIO_DEVICE_DEFAULT_RECORDING };
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 1, 22050 };
    int i, j;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    for (i = 0; i < SDL_arraysize(devices); ++i) {
        audio_OpenInCallbackTest test;
        SDL_AudioDeviceID device;
        SDL_AudioStream *stream;
        bool result = true;

        SDLTest_Log("%s", (devices[i] == SDL_AUDIO_DEVICE_DEFAULT_RECORDING) ? "Recording" : "Playback");
        SDL_zero(test);
        test.devid = devices[i];
        test.first.called = SDL_CreateSemaphore(0);
        test.second.called = SDL_CreateSemaphore(0);
        test.stream = SDL_CreateAudioStream(&spec, &spec);
        stream = SDL_CreateAudioStream(&spec, &spec);
        if (devices[i] == SDL_AUDIO_DEVICE_DEFAULT_RECORDING) {
            SDL_SetAudioStreamPutCallback(test.stream, audio_closeDeviceOnCall, &test.second);
            SDL_SetAudioStreamPutCallback(stream, audio_openDeviceOnCall, &test);
        } else {
            SDL_SetAudioStreamGetCallback(test.stream, audio_closeDeviceOnCall, &test.second);
            SDL_SetAudioStreamGetCallback(stream, audio_openDeviceOnCall, &test);
        }
        device = SDL_OpenAudioDevice(devices[i], &spec);
        SDLTest_AssertCheck(device != 0, "Open a device: %s", device ? "ok" : SDL_GetError());
        SDL_BindAudioStream(device, stream);

        for (j = 0; j < 4 && result; ++j) {
            result = SDL_WaitSemaphoreTimeout(test.first.called, 5000);
        }
        SDLTest_AssertCheck(result == true, "The stream of the first device should be used");
        SDLTest_AssertCheck(test.device != 0, "The callback should open the device again");
        for (j = 0; j < 2 && result; ++j) {
            result = SDL_WaitSemaphoreTimeout(test.second.called, 5000);
        }
        SDLTest_AssertCheck(result == true, "The stream of the second device should be used");

        SDL_CloseAudioDevice(device);
        SDL_CloseAudioDevice(test.device);
        SDL_DestroyAudioStream(stream);
        SDL_DestroyAudioStream(test.stream);
        SDL_DestroySemaphore(test.first.called);
        SDL_DestroySemaphore(test.second.called);
    }

    return TEST_COMPLETED;
}

/**
 * Check which gains a device accepts
 *
 * \sa SDL_SetAudioDeviceGain
 * \sa SDL_GetAudioDeviceGain
 */
static int SDLCALL audio_invalidDeviceGain(void *arg)
{
    const union
    {
        Uint32 bits;
        float value;
    } positive_nan = { 0x7FC00000 }, negative_nan = { 0xFFC00000 };
    const struct
    {
        float value;
        bool valid;
    } tests[] = {
        { 0.0f, true },
        { 2.0f, true },
        { -1.0f, false },
        { positive_nan.value, false },
        { 0.5f, true },
        { negative_nan.value, false }
    };
    SDL_AudioDeviceID device;
    float expected = 1.0f;
    int i;

    if (!audio_haveDummyDevices()) {
        return TEST_SKIPPED;
    }

    device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    SDLTest_AssertCheck(device != 0, "Open a playback device: %s", device ? "ok" : SDL_GetError());

    for (i = 0; i < SDL_arraysize(tests); ++i) {
        const bool result = SDL_SetAudioDeviceGain(device, tests[i].value);
        const float gain = SDL_GetAudioDeviceGain(device);
        SDLTest_AssertCheck(result == tests[i].valid, "SDL_SetAudioDeviceGain(%f) should return %d, got %d", tests[i].value, tests[i].valid, result);
        if (tests[i].valid) {
            expected = tests[i].value;
        }
        SDLTest_AssertCheck(gain == expected, "The gain should be %f, got %f", expected, gain);
    }

    SDL_CloseAudioDevice(device);

    return TEST_COMPLETED;
}

/* ================= Test Case References ================== */

/* Audio test cases */
static const SDLTest_TestCaseReference audioTestGetAudioFormatName = {
    audio_getAudioFormatName, "audio_getAudioFormatName", "Call to SDL_GetAudioFormatName", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest1 = {
    audio_enumerateAndNameAudioDevices, "audio_enumerateAndNameAudioDevices", "Enumerate and name available audio devices (playback and recording)", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest2 = {
    audio_enumerateAndNameAudioDevicesNegativeTests, "audio_enumerateAndNameAudioDevicesNegativeTests", "Negative tests around enumeration and naming of audio devices.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest3 = {
    audio_printAudioDrivers, "audio_printAudioDrivers", "Checks available audio driver names.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest4 = {
    audio_printCurrentAudioDriver, "audio_printCurrentAudioDriver", "Checks current audio driver name with initialized audio.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest5 = {
    audio_buildAudioStream, "audio_buildAudioStream", "Builds various audio conversion structures.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest6 = {
    audio_buildAudioStreamNegative, "audio_buildAudioStreamNegative", "Checks calls with invalid input to SDL_CreateAudioStream", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest7 = {
    audio_getAudioStatus, "audio_getAudioStatus", "Checks current audio status.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest8 = {
    audio_openCloseAndGetAudioStatus, "audio_openCloseAndGetAudioStatus", "Opens and closes audio device and get audio status.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest9 = {
    audio_lockUnlockOpenAudioDevice, "audio_lockUnlockOpenAudioDevice", "Locks and unlocks an open audio device.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest10 = {
    audio_convertAudio, "audio_convertAudio", "Convert audio using available formats.", TEST_ENABLED
};

/* TODO: enable test when SDL_AudioDeviceConnected has been implemented.           */

static const SDLTest_TestCaseReference audioTest11 = {
    audio_openCloseAudioDeviceConnected, "audio_openCloseAudioDeviceConnected", "Opens and closes audio device and get connected status.", TEST_DISABLED
};

static const SDLTest_TestCaseReference audioTest12 = {
    audio_quitInitAudioSubSystem, "audio_quitInitAudioSubSystem", "Quit and re-init audio subsystem.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest13 = {
    audio_initQuitAudio, "audio_initQuitAudio", "Init and quit audio drivers directly.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest14 = {
    audio_initOpenCloseQuitAudio, "audio_initOpenCloseQuitAudio", "Cycle through init, open, close and quit with various audio specs.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest15 = {
    audio_pauseUnpauseAudio, "audio_pauseUnpauseAudio", "Pause and Unpause audio for various audio specs while testing callback.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest16 = {
    audio_resampleLoss, "audio_resampleLoss", "Check signal-to-noise ratio and maximum error of audio resampling.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest17 = {
    audio_convertAccuracy, "audio_convertAccuracy", "Check accuracy converting between audio formats.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTest18 = {
    audio_formatChange, "audio_formatChange", "Check handling of format changes.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestResampleHugeRate = {
    audio_resampleHugeRate, "audio_resampleHugeRate", "Convert audio that has a huge sample rate.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestPutPlanarDataTooLarge = {
    audio_putPlanarDataTooLarge, "audio_putPlanarDataTooLarge", "Put more planar data than an int can count.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestChangeFormatInCallback = {
    audio_changeFormatInCallback, "audio_changeFormatInCallback", "Change the output format of a stream in its callbacks.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestSameChannelMapOnBothEnds = {
    audio_sameChannelMapOnBothEnds, "audio_sameChannelMapOnBothEnds", "Use the same channel map for the input and output of a stream.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestPutPlanarDataSilence = {
    audio_putPlanarDataSilence, "audio_putPlanarDataSilence", "Put planar data without arrays for some or all channels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestPutPlanarDataOutOfMemory = {
    audio_putPlanarDataOutOfMemory, "audio_putPlanarDataOutOfMemory", "Run out of memory when putting planar data.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestFrequencyRatioLength = {
    audio_frequencyRatioLength, "audio_frequencyRatioLength", "Check the length of audio with a frequency ratio.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestInvalidRatioAndGain = {
    audio_invalidRatioAndGain, "audio_invalidRatioAndGain", "Set frequency ratios and gains that are out of range.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestGetCallbackAdditionalAmount = {
    audio_getCallbackAdditionalAmount, "audio_getCallbackAdditionalAmount", "Supply exactly the data that a get callback is asked for.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestCreateStreamOutOfMemory = {
    audio_createStreamOutOfMemory, "audio_createStreamOutOfMemory", "Run out of memory when creating a stream.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestPutWhileDestroying = {
    audio_putWhileDestroying, "audio_putWhileDestroying", "Destroy a stream with a callback that adds more data.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestReadToUnalignedBuffer = {
    audio_readToUnalignedBuffer, "audio_readToUnalignedBuffer", "Read converted audio to unaligned addresses.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestUseStreamInCompleteCallback = {
    audio_useStreamInCompleteCallback, "audio_useStreamInCompleteCallback", "Use a stream in the callback of data that is complete.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestReadInCompleteCallbackAfterFlush = {
    audio_readInCompleteCallbackAfterFlush, "audio_readInCompleteCallbackAfterFlush", "Read in the callback of data before a flush.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestReadInCompleteCallbackOfClear = {
    audio_readInCompleteCallbackOfClear, "audio_readInCompleteCallbackOfClear", "Put and read data in the callback of data that is cleared.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestRecordingDeviceGain = {
    audio_recordingDeviceGain, "audio_recordingDeviceGain", "Record with a gain on the device.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestPostmixAfterReopen = {
    audio_postmixAfterReopen, "audio_postmixAfterReopen", "Reopen a device with a better format while it has a postmix callback.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestRecordingSharedDevice = {
    audio_recordingSharedDevice, "audio_recordingSharedDevice", "Record with two logical devices, with and without postmix callbacks.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestOpenDeviceManyChannels = {
    audio_openDeviceManyChannels, "audio_openDeviceManyChannels", "Open devices with more channels than SDL supports.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestRecordingChannelMapFloat = {
    audio_recordingChannelMapFloat, "audio_recordingChannelMapFloat", "Record in float format with an input channel map.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestRecordingChannelMapPostmix = {
    audio_recordingChannelMapPostmix, "audio_recordingChannelMapPostmix", "Record with a postmix callback and an input channel map.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestRecordingChannelMapSwap = {
    audio_recordingChannelMapSwap, "audio_recordingChannelMapSwap", "Record with an input channel map that swaps channels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestBoundStreamChannelMap = {
    audio_boundStreamChannelMap, "audio_boundStreamChannelMap", "Change devices that have a stream with a channel map.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestClosedDeviceFormat = {
    audio_closedDeviceFormat, "audio_closedDeviceFormat", "Get the format of a device that was opened and closed.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestInputChannelMapQueuedTracks = {
    audio_inputChannelMapQueuedTracks, "audio_inputChannelMapQueuedTracks", "Read data with an input channel map from many queued tracks.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestClearFromCompleteCallback = {
    audio_clearFromCompleteCallback, "audio_clearFromCompleteCallback", "Clear a stream from the callback of a completed buffer.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestPutFromCompleteCallback = {
    audio_putFromCompleteCallback, "audio_putFromCompleteCallback", "Put the next sound into a stream from the callback of a completed buffer.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestQueryFromCompleteCallback = {
    audio_queryFromCompleteCallback, "audio_queryFromCompleteCallback", "Query the stream from the callback of a completed buffer.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestInputChannelMapResample = {
    audio_inputChannelMapResample, "audio_inputChannelMapResample", "Resample data with an input channel map.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestReadWholeNoCopyBuffer = {
    audio_readWholeNoCopyBuffer, "audio_readWholeNoCopyBuffer", "Reuse a buffer after all of it was read from the stream.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestConvertToUnalignedBuffer = {
    audio_convertToUnalignedBuffer, "audio_convertToUnalignedBuffer", "Read converted data into a buffer that isn't aligned.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadMSADPCMFactLength = {
    audio_loadMSADPCMFactLength, "audio_loadMSADPCMFactLength", "Limit MS ADPCM files to every number of sample frames.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadIMAADPCMPartialSubBlock = {
    audio_loadIMAADPCMPartialSubBlock, "audio_loadIMAADPCMPartialSubBlock", "Load IMA ADPCM files that end in the middle of a sub-block.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadIMAADPCMDropFrame = {
    audio_loadIMAADPCMDropFrame, "audio_loadIMAADPCMDropFrame", "Load truncated IMA ADPCM files up to the last complete sample frame.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadPCMSmallBlockAlign = {
    audio_loadPCMSmallBlockAlign, "audio_loadPCMSmallBlockAlign", "Load PCM files without a proper block alignment.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadTruncatedWave = {
    audio_loadTruncatedWave, "audio_loadTruncatedWave", "Load a truncated WAVE file with all truncation hints.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadIMAADPCMDropFrameInHeader = {
    audio_loadIMAADPCMDropFrameInHeader, "audio_loadIMAADPCMDropFrameInHeader", "Load IMA ADPCM files that end in the header of a block.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadMSADPCMCoefficientIndex = {
    audio_loadMSADPCMCoefficientIndex, "audio_loadMSADPCMCoefficientIndex", "Load MS ADPCM files with valid and invalid coefficient indices.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadMSADPCMLargePrediction = {
    audio_loadMSADPCMLargePrediction, "audio_loadMSADPCMLargePrediction", "Load MS ADPCM files with extreme coefficients.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadWaveWithoutRIFF = {
    audio_loadWaveWithoutRIFF, "audio_loadWaveWithoutRIFF", "Load WAVE data without a RIFF header from the middle of a stream.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestLoadWaveManyChannels = {
    audio_loadWaveManyChannels, "audio_loadWaveManyChannels", "Load WAVE files with many channels.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestUnbindDeviceStream = {
    audio_unbindDeviceStream, "audio_unbindDeviceStream", "Try to unbind a stream that owns its device.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestCloseDeviceInCallback = {
    audio_closeDeviceInCallback, "audio_closeDeviceInCallback", "Close a device in the callback of its stream.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestOpenDeviceInCallback = {
    audio_openDeviceInCallback, "audio_openDeviceInCallback", "Open a device with a better format in a callback.", TEST_ENABLED
};

static const SDLTest_TestCaseReference audioTestInvalidDeviceGain = {
    audio_invalidDeviceGain, "audio_invalidDeviceGain", "Set gains of a device that are out of range.", TEST_ENABLED
};

/* Sequence of Audio test cases */
static const SDLTest_TestCaseReference *audioTests[] = {
    &audioTestGetAudioFormatName,
    &audioTest1, &audioTest2, &audioTest3, &audioTest4, &audioTest5, &audioTest6,
    &audioTest7, &audioTest8, &audioTest9, &audioTest10, &audioTest11,
    &audioTest12, &audioTest13, &audioTest14, &audioTest15, &audioTest16,
    &audioTest17, &audioTest18,
    &audioTestResampleHugeRate,
    &audioTestPutPlanarDataTooLarge,
    &audioTestChangeFormatInCallback,
    &audioTestSameChannelMapOnBothEnds,
    &audioTestPutPlanarDataSilence,
    &audioTestPutPlanarDataOutOfMemory,
    &audioTestFrequencyRatioLength,
    &audioTestInvalidRatioAndGain,
    &audioTestGetCallbackAdditionalAmount,
    &audioTestCreateStreamOutOfMemory,
    &audioTestPutWhileDestroying,
    &audioTestReadToUnalignedBuffer,
    &audioTestUseStreamInCompleteCallback,
    &audioTestReadInCompleteCallbackAfterFlush, &audioTestReadInCompleteCallbackOfClear,
    &audioTestRecordingDeviceGain, &audioTestPostmixAfterReopen, &audioTestRecordingSharedDevice,
    &audioTestOpenDeviceManyChannels, &audioTestRecordingChannelMapFloat,
    &audioTestRecordingChannelMapPostmix, &audioTestRecordingChannelMapSwap,
    &audioTestBoundStreamChannelMap, &audioTestClosedDeviceFormat,
    &audioTestInputChannelMapQueuedTracks,
    &audioTestClearFromCompleteCallback,
    &audioTestPutFromCompleteCallback,
    &audioTestQueryFromCompleteCallback,
    &audioTestInputChannelMapResample,
    &audioTestReadWholeNoCopyBuffer,
    &audioTestConvertToUnalignedBuffer,
    &audioTestLoadMSADPCMFactLength,
    &audioTestLoadIMAADPCMPartialSubBlock,
    &audioTestLoadIMAADPCMDropFrame,
    &audioTestLoadPCMSmallBlockAlign,
    &audioTestLoadTruncatedWave,
    &audioTestLoadIMAADPCMDropFrameInHeader,
    &audioTestLoadMSADPCMCoefficientIndex,
    &audioTestLoadMSADPCMLargePrediction,
    &audioTestLoadWaveWithoutRIFF,
    &audioTestLoadWaveManyChannels,
    &audioTestUnbindDeviceStream,
    &audioTestCloseDeviceInCallback,
    &audioTestOpenDeviceInCallback,
    &audioTestInvalidDeviceGain,
    NULL
};

/* Audio test suite (global) */
SDLTest_TestSuiteReference audioTestSuite = {
    "Audio",
    audioSetUp,
    audioTests,
    audioTearDown
};
