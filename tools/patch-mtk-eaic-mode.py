#!/usr/bin/env python3
"""Use EAIC mode 3 so incoming calls alert without framework approval.

The stock libmtk-ril sends AT+EAIC=2 at RIL init
(RmcCallControlCommonRequestHandler's constructor). In mode 2 the modem
holds an incoming call in alerting until the framework explicitly
approves it: it reports the call through the MTK vendor extension
indication (incomingCallIndication) and waits for a setCallIndication
reply. The MediaTek telephony framework registers those MTK callbacks
via IRadio::setResponseFunctionsMtk and approves each call; AOSP RILJ
never does, so on LineageOS the indication is dropped in librilfusion
(mRadioIndicationMtk == NULL) and the caller rings out unanswered
while the callee never rings.

Mode 3 makes the modem approve incoming calls itself and report them
through the standard call-state indication, which AOSP RILJ already
handles (this is the same one-character change phh's GSI applied with
sed on MTK devices). The command string is patched in place, so the
blob layout is unchanged. Idempotent: re-running finds AT+EAIC=3 and
does nothing. Fails loudly if neither form is found exactly once, so
an unexpected blob build is never silently mis-patched.
"""

import sys

OLD = b"AT+EAIC=2\x00"
NEW = b"AT+EAIC=3\x00"


def main(path):
    with open(path, "rb") as blob:
        data = bytearray(blob.read())

    if data[:4] != b"\x7fELF":
        raise SystemExit("%s: not an ELF file" % path)

    old_count = data.count(OLD)
    new_count = data.count(NEW)
    if old_count == 0 and new_count == 1:
        print("%s: already patched (AT+EAIC=3)" % path)
        return
    if old_count != 1 or new_count != 0:
        raise SystemExit(
            "%s: expected exactly one AT+EAIC=2 and no AT+EAIC=3, "
            "found %d x AT+EAIC=2, %d x AT+EAIC=3"
            % (path, old_count, new_count))

    offset = data.find(OLD)
    data[offset:offset + len(OLD)] = NEW
    with open(path, "wb") as blob:
        blob.write(data)
    print("%s: patched AT+EAIC=2 -> AT+EAIC=3 at file offset %#x"
          % (path, offset))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: %s libmtk-ril.so" % sys.argv[0])
    main(sys.argv[1])
