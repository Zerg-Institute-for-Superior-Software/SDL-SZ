/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of CoreAudio that SDL uses. The values of the constants are made up. regress_apple_coreaudio.m has the
   functions. */
#ifndef fake_CoreAudio_h_
#define fake_CoreAudio_h_

#include <CoreFoundation/CoreFoundation.h>
#include <sys/types.h>

typedef double Float64;
typedef SInt32 OSStatus;

enum
{
    noErr = 0,
    kAudioHardwareNoError = 0,
    kAudioHardwareUnknownPropertyError = 1,
    kAudioHardwareBadDeviceError = 2
};

/* Devices and their properties */

typedef UInt32 AudioObjectID;
typedef AudioObjectID AudioDeviceID;

#define kAudioObjectSystemObject ((AudioObjectID)1)

typedef struct
{
    UInt32 mSelector;
    UInt32 mScope;
    UInt32 mElement;
} AudioObjectPropertyAddress;

enum
{
    kAudioHardwarePropertyDevices = 1,
    kAudioHardwarePropertyDefaultOutputDevice,
    kAudioHardwarePropertyDefaultInputDevice,
    kAudioDevicePropertyDeviceIsAlive,
    kAudioDevicePropertyStreamConfiguration,
    kAudioDevicePropertyNominalSampleRate,
    kAudioDevicePropertyDeviceUID,
    kAudioDevicePropertyHogMode,
    kAudioObjectPropertyName
};

enum
{
    kAudioObjectPropertyScopeGlobal,
    kAudioDevicePropertyScopeInput,
    kAudioDevicePropertyScopeOutput
};

enum
{
    kAudioObjectPropertyElementMaster /* the name before macOS 12 */
};

typedef OSStatus (*AudioObjectPropertyListenerProc)(AudioObjectID object, UInt32 num_addresses, const AudioObjectPropertyAddress *addresses, void *userdata);

extern OSStatus AudioObjectGetPropertyDataSize(AudioObjectID object, const AudioObjectPropertyAddress *address, UInt32 qualifier_size, const void *qualifier, UInt32 *size);
extern OSStatus AudioObjectGetPropertyData(AudioObjectID object, const AudioObjectPropertyAddress *address, UInt32 qualifier_size, const void *qualifier, UInt32 *size, void *data);
extern OSStatus AudioObjectAddPropertyListener(AudioObjectID object, const AudioObjectPropertyAddress *address, AudioObjectPropertyListenerProc callback, void *userdata);
extern OSStatus AudioObjectRemovePropertyListener(AudioObjectID object, const AudioObjectPropertyAddress *address, AudioObjectPropertyListenerProc callback, void *userdata);

/* Audio data */

typedef struct
{
    UInt32 mNumberChannels;
    UInt32 mDataByteSize;
    void *mData;
} AudioBuffer;

typedef struct
{
    UInt32 mNumberBuffers;
    AudioBuffer mBuffers[1];
} AudioBufferList;

enum
{
    kAudioFormatLinearPCM = 1
};

enum
{
    kLinearPCMFormatFlagIsFloat = 1,
    kLinearPCMFormatFlagIsBigEndian = 2,
    kLinearPCMFormatFlagIsSignedInteger = 4,
    kLinearPCMFormatFlagIsPacked = 8
};

typedef struct
{
    Float64 mSampleRate;
    UInt32 mFormatID;
    UInt32 mFormatFlags;
    UInt32 mBytesPerPacket;
    UInt32 mFramesPerPacket;
    UInt32 mBytesPerFrame;
    UInt32 mChannelsPerFrame;
    UInt32 mBitsPerChannel;
} AudioStreamBasicDescription;

typedef struct
{
    int unused;
} AudioTimeStamp;

typedef struct
{
    int unused;
} AudioStreamPacketDescription;

enum
{
    kAudioChannelLayoutTag_Mono = 1, /* C */
    kAudioChannelLayoutTag_Stereo,       /* L R */
    kAudioChannelLayoutTag_DVD_4,        /* L R LFE */
    kAudioChannelLayoutTag_Quadraphonic, /* L R Ls Rs */
    kAudioChannelLayoutTag_DVD_6,        /* L R LFE Ls Rs */
    kAudioChannelLayoutTag_DVD_12,       /* L R C LFE Ls Rs */
    kAudioChannelLayoutTag_MPEG_6_1_A,   /* L R C LFE Ls Rs Cs */
    kAudioChannelLayoutTag_WAVE_6_1,     /* L R C LFE Cs Ls Rs */
    kAudioChannelLayoutTag_MPEG_7_1_C,   /* L R C LFE Ls Rs Rls Rrs */
    kAudioChannelLayoutTag_WAVE_7_1      /* L R C LFE Rls Rrs Ls Rs */
};

typedef struct
{
    UInt32 mChannelLayoutTag;
} AudioChannelLayout;

#endif /* fake_CoreAudio_h_ */
