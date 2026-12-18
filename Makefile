# Retrosave (retrosave.games)
# Build with BlocksDS. Needs these extra packages:
#   wf-pacman -Sy toolchain-gcc-arm-none-eabi-zlib blocksds-mbedtls blocksds-libcurl

# Prefer a wf-pacman install, so make also works without the env variables.
BLOCKSDS	?= $(firstword $(wildcard /opt/wonderful/thirdparty/blocksds/core) /opt/blocksds/core)
BLOCKSDSEXT	?= $(firstword $(wildcard /opt/wonderful/thirdparty/blocksds/external) /opt/blocksds/external)
WONDERFUL_TOOLCHAIN	?= /opt/wonderful

NAME		:= Retrosave
GAME_TITLE	:= Retrosave
GAME_SUBTITLE	:= retrosave.games
GAME_AUTHOR	:= Scaletta
GAME_ICON	:= icon.bmp

SOURCEDIRS	:= source
INCLUDEDIRS	:= source

# The app's Google OAuth client ("TVs and Limited Input devices"). Set these in
# local.mk or the environment (CI uses GitHub secrets). Users can still
# override them in /savesync/config.ini.
SAVESYNC_CLIENT_ID	?=
SAVESYNC_CLIENT_SECRET	?=
-include local.mk
ifneq ($(strip $(SAVESYNC_CLIENT_ID)),)
DEFINES		+= -DSAVESYNC_CLIENT_ID='"$(SAVESYNC_CLIENT_ID)"' \
		   -DSAVESYNC_CLIENT_SECRET='"$(SAVESYNC_CLIENT_SECRET)"'
endif

# Version shown in the app and compared for updates. The release workflow
# sets it from the git tag; otherwise main.cpp's default is used.
APP_VERSION	?=
ifneq ($(strip $(APP_VERSION)),)
DEFINES		+= -DAPP_VERSION='"$(APP_VERSION)"'
endif

# Own ARM7 core (arm7/): the default DSWiFi core plus a command that resets
# the DSi WiFi chip before exiting.
ARM7ELF		:= arm7/arm7.elf
DSWIFI9		:= -ldswifi9
ARM7DEBUG	:= 0

# make WIFI_DEBUG=1: a build that shows DSWiFi's log while connecting
# (Retrosave-wifidebug.nds, debug versions of DSWiFi and libnds on the ARM7).
ifeq ($(WIFI_DEBUG),1)
NAME		:= Retrosave-wifidebug
DEFINES		+= -DWIFI_DEBUG
ARM7ELF		:= arm7/arm7_debug.elf
DSWIFI9		:= -ldswifi9d
ARM7DEBUG	:= 1
endif

LIBS		:= $(DSWIFI9) -lnds9 -lmbedcrypto -lmbedtls -lmbedx509 -lcurl -lz

LIBDIRS		:= $(BLOCKSDS)/libs/dswifi \
		   $(BLOCKSDS)/libs/libnds \
		   $(BLOCKSDSEXT)/mbedtls \
		   $(BLOCKSDSEXT)/libcurl

include $(BLOCKSDS)/sys/default_makefiles/rom_arm9/Makefile


$(ROM): $(ARM7ELF)

# Also rebuilt when the DSWiFi library changes (it's patched, tools/patches)
$(ARM7ELF): $(wildcard arm7/source/*.c) arm7/Makefile $(wildcard $(BLOCKSDS)/libs/dswifi/lib/libdswifi7*.a)
	@+$(MAKE) -C arm7 --no-print-directory NAME=arm7 BLOCKSDS=$(BLOCKSDS) \
		WONDERFUL_TOOLCHAIN=$(WONDERFUL_TOOLCHAIN) DEBUG_LIBS=$(ARM7DEBUG) \
		BUILDDIR=build/$(notdir $(basename $(ARM7ELF))) ELF=$(notdir $(ARM7ELF))

clean: clean-arm7
.PHONY: clean-arm7
clean-arm7:
	@$(MAKE) -C arm7 --no-print-directory clean NAME=arm7 BLOCKSDS=$(BLOCKSDS)
	@rm -rf arm7/build arm7/arm7.elf arm7/arm7_debug.elf

# Build and start the ROM in melonDS. Works from WSL with a Windows melonDS.
.PHONY: run
run: $(ROM)
	@test -n "$(MELONDS)" || { echo "Set MELONDS in local.mk (see local.mk.example)"; exit 1; }
	@echo "  RUN     $(ROM)"
	@if command -v wslpath >/dev/null 2>&1; then \
		nohup "$(MELONDS)" "$$(wslpath -w $(ROM))" >/dev/null 2>&1 & \
	else \
		nohup "$(MELONDS)" "$(ROM)" >/dev/null 2>&1 & \
	fi
