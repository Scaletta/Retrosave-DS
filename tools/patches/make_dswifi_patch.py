#!/usr/bin/env python3
# Writes the change in dswifi-fw-timeout.patch into a clean dswifi checkout.
# Usage: make_dswifi_patch.py [dswifi dir]; then `git diff > dswifi-fw-timeout.patch`.
#
# In DSi mode DSWiFi launches the WiFi firmware that the DSi loaded at
# power-on. That only works once per power-on: on a later start the firmware
# never reports ready and DSWiFi waits forever, which also blocks the ARM7.
# This adds a timeout so the start fails instead.
import os
import sys

root = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser("~/.cache/blocksds-sdk/libs/dswifi")


def rep(path, old, new):
    p = os.path.join(root, path)
    s = open(p).read()
    assert old in s, (path, old[:40])
    open(p, "w").write(s.replace(old, new, 1))


rep("source/arm7/twl/card.twl.c", """    while (1)
    {
        u32 is_ready = wifi_card_read_intern_word(device_host_interest_addr + 0x58);
        if (is_ready == 1)
            break;

        ioDelay(0x1000);
    }
""", """    // Wait for the firmware, but not forever: the firmware the DSi loaded at
    // power-on can only be launched once, and a second launch never answers.
    for (u32 tries = 0; ; tries++)
    {
        u32 is_ready = wifi_card_read_intern_word(device_host_interest_addr + 0x58);
        if (is_ready == 1)
            break;

        if (tries > 100000)
        {
            WLOG_PUTS("T: FW didn't start\\n");
            WLOG_FLUSH();
            return -1;
        }

        ioDelay(0x1000);
    }
""")
print("patched", root)
