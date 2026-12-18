// SPDX-License-Identifier: Zlib
// SPDX-FileNotice: Modified from the original version by the BlocksDS project.
//
// Copyright (C) 2005 Michael Noland (joat)
// Copyright (C) 2005 Jason Rogers (Dovoto)
// Copyright (C) 2005-2015 Dave Murphy (WinterMute)
// Copyright (C) 2023 Antonio Niño Díaz

// ARM7 core of Retrosave DS: the BlocksDS default core (DSWiFi, no audio)
// plus one command to put the DSi WiFi chip back the way the system left it
// before the app exits. See wifi_release() below.

#include <nds.h>


#if defined(USE_MAXMOD) && defined(USE_LIBXM7)
#error "Only one audio library can be used"
#endif

#if defined(USE_DSWIFI)
#include <dswifi7.h>
#endif

#if defined(USE_MAXMOD)
#include <maxmod7.h>
#endif

#if defined(USE_LIBXM7)
#include <libxm7.h>

// Assign FIFO_USER_07 channel to LibXM7
#define FIFO_LIBXM7 FIFO_USER_07

void XM7_Value32Handler(u32 command, void *userdata)
{
    (void)userdata;

    XM7_ModuleManager_Type *module = (XM7_ModuleManager_Type *)command;

    if (module == NULL)
        XM7_StopModule();
    else
        XM7_PlayModule(module);
}
#endif

#if defined(USE_DSWIFI)
#include <dsiwifi7_bmi.h>

// FIFO channel shared with the ARM9 (source/main.cpp).
#define FIFO_RETROSAVE      FIFO_USER_01
#define RS_CMD_WIFI_RELEASE 1

static volatile bool wifi_release_requested = false;

static void retrosave_fifo_handler(u32 value, void *userdata)
{
    (void)userdata;
    if (value == RS_CMD_WIFI_RELEASE)
        wifi_release_requested = true;
}

// DSWiFi can't fully shut down the DSi (Atheros) WiFi chip: it stays with
// its SDIO interrupt armed and the WiFi GPIO in DSi mode. Loaders started
// after the app (like the DSpico launcher) then hang when they boot homebrew.
// Called after Wifi_DisableWifi() has stopped the library: switches the card
// interrupts off, soft-resets the chip and puts WiFi back in DS mode.
//
// A second DSi-mode WiFi start still fails until the DSi is switched off and
// on: the firmware the DSi loaded at power-on can only be launched once.
static void wifi_release(void)
{
    int oldIME = enterCriticalSection();

    ath6k_deinit_hw();                   // Card interrupts off
    // Soft reset (CCCR I/O abort, RES bit): enough for the launcher.
    SDIO_func0_write_u8(0x06, 0x08);
    swiDelay(20 * 134056);               // ~20 ms

    gpioSetWifiMode(GPIO_WIFI_MODE_NTR); // Back to DS WiFi, the boot default
    swiDelay(5 * 134056);

    leaveCriticalSection(oldIME);
}
#endif

volatile bool exit_loop = false;

void power_button_callback(void)
{
    exit_loop = true;
}

void vblank_handler(void)
{
    inputGetAndSend();
}

int main(void)
{
#if defined(DEBUG_LIBS)
    // The ARM9 exception handler can trap data aborts and undefined instruction
    // exceptions. However, the ARM7 handler can only trap undefined
    // instructions. When an exception happens, a message is sent to the ARM9 to
    // display the crash information.
    defaultExceptionHandler();
#endif

    // Initialize sound hardware
    // Required for some functions within libnds
    enableSound();

    // Read user information from the firmware (name, birthday, etc)
    readUserSettings();

    // Stop LED blinking
    ledBlink(0);

    // Using the calibration values read from the firmware with
    // readUserSettings(), calculate some internal values to convert raw
    // coordinates into screen coordinates.
    touchInit();

    irqInit();
    fifoInit();

    // Enable the system counter
    systemCounterSetup();

#if defined(USE_DSWIFI)
    installWifiFIFO();
    fifoSetValue32Handler(FIFO_RETROSAVE, retrosave_fifo_handler, NULL);
#endif

    // Required for some functions within libnds
    installSoundFIFO();

    installSystemFIFO(); // Sleep mode, storage, firmware...
    if (isDSiMode())
        installCameraFIFO();

#if defined(USE_MAXMOD)
    // Initialize Maxmod. It uses timer 0 internally.
    mmInstall(FIFO_MAXMOD);
#endif

#if defined(USE_LIBXM7)
    // Initialize LibXM7. It uses timer 0 internally.
    XM7_Initialize();
    // Setup the FIFO handler for LibXM7
    fifoSetValue32Handler(FIFO_LIBXM7, XM7_Value32Handler, 0);
#endif

    // This sets a callback that is called when the power button in a DSi
    // console is pressed. It has no effect in a DS.
    setPowerButtonCB(power_button_callback);

    // Read current date from the RTC and setup a task to update the time
    // regularly. The task simply adds one second every time, it doesn't read
    // the date. Reading the RTC is very slow, so it's a bad idea to do it
    // frequently.
    initClockIRQSystemTask();

    // Now that the FIFO is setup we can start sending input data to the ARM9.
    irqSet(IRQ_VBLANK, vblank_handler);
    irqEnable(IRQ_VBLANK);

    while (!exit_loop)
    {
        const uint16_t key_mask = KEY_SELECT | KEY_START | KEY_L | KEY_R;
        uint16_t keys_pressed = ~REG_KEYINPUT;

        if ((keys_pressed & key_mask) == key_mask)
            exit_loop = true;

#if defined(USE_DSWIFI)
        if (wifi_release_requested)
        {
            wifi_release_requested = false;
            if (isDSiMode())
                wifi_release();
            fifoSendValue32(FIFO_RETROSAVE, RS_CMD_WIFI_RELEASE); // Done
        }
#endif

        cothread_yield_irq(IRQ_VBLANK);
    }

    return 0;
}
