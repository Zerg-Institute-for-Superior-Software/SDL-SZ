/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* An audio stream that plays as fast as it gets data */
#ifndef fake_mdaaudiooutputstream_h_
#define fake_mdaaudiooutputstream_h_

#include <e32base.h>
#include <mda/common/audio.h>

/* The test implements this. It's called on the thread that writes to the stream. */
void FakePlayAudio(const TUint8 *data, TInt length);

class MMdaAudioOutputStreamCallback
{
public:
    virtual void MaoscOpenComplete(TInt aError) = 0;
    virtual void MaoscBufferCopied(TInt aError, const TDesC8 &aBuffer) = 0;
    virtual void MaoscPlayComplete(TInt aError) = 0;
};

class CMdaAudioOutputStream : public CActive
{
public:
    static CMdaAudioOutputStream *NewL(MMdaAudioOutputStreamCallback &aCallback)
    {
        CMdaAudioOutputStream *stream = new (ELeave) CMdaAudioOutputStream(aCallback);
        CActiveScheduler::Add(stream);
        return stream;
    }

    void Open(TMdaPackage *aSettings)
    {
        iStatus = KErrNone;
        SetActive();
    }
    void SetAudioPropertiesL(TInt aSampleRate, TInt aChannels) {}
    TInt MaxVolume() { return 9; }
    void SetVolume(TInt aVolume) {}
    void WriteL(const TDesC8 &aData)
    {
        if (IsActive()) {
            User::Leave(KErrInUse);
        }
        FakePlayAudio(aData.Ptr(), aData.Length());
        iData = &aData;
        iStatus = KErrNone;
        SetActive();
    }
    void Stop() { Cancel(); }

protected:
    void DoCancel() {}
    void RunL()
    {
        if (iData) {
            iCallback.MaoscBufferCopied(KErrNone, *iData);
        } else {
            iCallback.MaoscOpenComplete(KErrNone);
        }
    }

private:
    explicit CMdaAudioOutputStream(MMdaAudioOutputStreamCallback &aCallback) : CActive(EPriorityStandard), iCallback(aCallback), iData(NULL) {}

    MMdaAudioOutputStreamCallback &iCallback;
    const TDesC8 *iData;
};

#endif /* fake_mdaaudiooutputstream_h_ */
