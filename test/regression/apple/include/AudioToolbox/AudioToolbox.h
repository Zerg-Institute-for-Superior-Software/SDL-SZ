/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The audio queues of AudioToolbox, see CoreAudio.h */
#ifndef fake_AudioToolbox_h_
#define fake_AudioToolbox_h_

#include <CoreAudio/CoreAudio.h>

typedef struct FakeAudioQueue *AudioQueueRef;

typedef struct
{
    UInt32 mAudioDataBytesCapacity;
    void *mAudioData;
    UInt32 mAudioDataByteSize;
} AudioQueueBuffer, *AudioQueueBufferRef;

typedef void (*AudioQueueOutputCallback)(void *userdata, AudioQueueRef queue, AudioQueueBufferRef buffer);
typedef void (*AudioQueueInputCallback)(void *userdata, AudioQueueRef queue, AudioQueueBufferRef buffer, const AudioTimeStamp *start_time, UInt32 num_packets, const AudioStreamPacketDescription *packets);

enum
{
    kAudioQueueProperty_CurrentDevice,
    kAudioQueueProperty_ChannelLayout
};

extern OSStatus AudioQueueNewOutput(const AudioStreamBasicDescription *format, AudioQueueOutputCallback callback, void *userdata, CFRunLoopRef loop, CFStringRef mode, UInt32 flags, AudioQueueRef *queue);
extern OSStatus AudioQueueNewInput(const AudioStreamBasicDescription *format, AudioQueueInputCallback callback, void *userdata, CFRunLoopRef loop, CFStringRef mode, UInt32 flags, AudioQueueRef *queue);
extern OSStatus AudioQueueSetProperty(AudioQueueRef queue, UInt32 property, const void *data, UInt32 size);
extern OSStatus AudioQueueAllocateBuffer(AudioQueueRef queue, UInt32 size, AudioQueueBufferRef *buffer);
extern OSStatus AudioQueueEnqueueBuffer(AudioQueueRef queue, AudioQueueBufferRef buffer, UInt32 num_packets, const AudioStreamPacketDescription *packets);
extern OSStatus AudioQueueStart(AudioQueueRef queue, const AudioTimeStamp *start_time);
extern OSStatus AudioQueueFlush(AudioQueueRef queue);
extern OSStatus AudioQueueStop(AudioQueueRef queue, Boolean immediate);
extern OSStatus AudioQueueDispose(AudioQueueRef queue, Boolean immediate);

#endif /* fake_AudioToolbox_h_ */
