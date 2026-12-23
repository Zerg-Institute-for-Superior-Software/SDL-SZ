/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#ifndef fake_mda_common_audio_h_
#define fake_mda_common_audio_h_

#include <e32std.h>

class TMdaPackage
{
};

class TMdaAudioDataSettings : public TMdaPackage
{
public:
    enum TAudioCaps
    {
        ESampleRate8000Hz = 0x00000001,
        EChannelsMono = 0x00010000
    };

    TInt iSampleRate;
    TInt iChannels;
};

#endif /* fake_mda_common_audio_h_ */
