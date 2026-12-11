#!/usr/bin/env python3
"""Report audio_hw_device version 2.0 instead of 3.0 in the 8.1 MTK audio HAL.

AudioALSAHardware::open() sets common.version = AUDIO_DEVICE_API_VERSION_3_0
(mov r0, #0x300; stmib r5, {r0, r6}).  AudioFlinger then treats the HAL as
audio-patch capable and calls its createAudioPatch() implementation on every
playback start.  That implementation logs "+routing createAudioPatch
Mixer->a", asks AudioALSAStreamManager::setParameters() to apply
"routing=10", gets "do nothing, return" and fails the patch with EPERM, so
the output analog path is never configured and playback is silent even
though frames are written to the PCM.

With version 2.0, Device::supportsAudioPatches() returns false and
AudioFlinger's PlaybackThread::createAudioPatch_l() falls back to
mOutput->stream->setParameters("routing=<device>"), which the MTK HAL does
implement (AudioALSAStreamOut::routing()).

The patched instruction is the unique sequence

    movw r1, #0x4454 ; mov r0, #0x300 ; movt r1, #0x4857

in AudioALSAHardware::open() (ARM, vendor/lib/hw/audio.primary.mt6765.so).
Re-running is a no-op.
"""

import sys

OLD = bytes.fromhex("541404e3030ca0e3571844e3")
NEW = bytes.fromhex("541404e3020ca0e3571844e3")


def main(path):
    data = bytearray(open(path, "rb").read())
    count = data.count(OLD)
    if count == 0:
        if data.count(NEW) == 1:
            print(f"{path}: already patched")
            return 0
        print(f"{path}: expected pattern not found", file=sys.stderr)
        return 1
    if count != 1:
        print(f"{path}: pattern not unique ({count} matches)", file=sys.stderr)
        return 1
    i = data.find(OLD)
    data[i:i + len(NEW)] = NEW
    open(path, "wb").write(data)
    print(f"{path}: audio HAL device version 3.0 -> 2.0")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <blob>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
