#---------------------------------------------------------------------------------
# JKSV for Switch 2 (kaiHEN / libounce) build.
#
# Usage, from the jksv/ directory:
#
#   export DEVKITPRO=/opt/devkitpro
#   export PATH=$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/portlibs/switch/bin:$PATH
#   make -f switch2/Makefile
#
# This is the upstream devkitPro recursive Makefile with these changes:
# - libounce's switch2_rules replaces libnx's switch_rules (LIBNX -> libounce,
#   Switch 2 portlibs first, -D__SWITCH2__).
# - ARCH uses $(SWITCH2_CPU) (Cortex-A78C) instead of the Switch 1 flags.
# - The link spec is $(LIBNX)/switch.specs, i.e. libounce's switch.specs.
# - FsLib and SDLLib are built as static libraries by their own Makefiles, which
#   are patched to use the Switch 2 rules. They cannot be compiled straight into
#   the app: both ship an error.hpp that would resolve to JKSV's own error.hpp
#   from one shared include path.
# - switch2/ holds the port-only sources: the NACP compatibility shim and the
#   startup diagnostics. No linker stubs are needed (libounce defines the SDL2
#   keyboard/touch symbols).
# - sdl2-config and curl-config are not invoked: their --cflags carry Switch 1
#   -march flags that conflict with -mcpu=cortex-a78c, and sdl2-config --libs
#   puts -L$(DEVKITPRO)/libnx/lib before the libounce library path, which would
#   resolve -lnx to the Switch 1 library. The needed flags are spelled out.
#
# The outer pass defines everything and recurses into switch2/build with
# JKSV_SWITCH2_INNER=1; the inner pass re-evaluates the same definitions (it
# has TOPDIR from the environment) and gets the compile/link rules.
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

SELF := $(abspath $(lastword $(MAKEFILE_LIST)))

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libounce/switch2_rules

TARGET     := JKSV
BUILD      := $(TOPDIR)/switch2/build
SOURCES    := source source/appstates source/config source/curl source/data source/fs \
              source/keyboard source/logging source/remote source/strings source/sys \
              source/tasks source/ui \
              switch2/src
INCLUDES   := include \
              switch2/include \
              Libraries/FsLib/Switch/FsLib/include \
              Libraries/SDLLib/SDL/include
ROMFS      := $(TOPDIR)/romfs
APP_TITLE  := JKSV
APP_AUTHOR := JK
APP_VERSION:= 12.02.2025-s2
ICON       := $(TOPDIR)/icon.jpg

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE

CFLAGS := -g -Wall -O2 -ffunction-sections -fdata-sections \
          -I$(PORTLIBS)/include/freetype2 -I$(PORTLIBS)/include/SDL2 -D_REENTRANT -DCURL_STATICLIB \
          $(ARCH) $(DEFINES)

ASFLAGS := -g $(ARCH)
LDFLAGS = -specs=$(LIBNX)/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBDIRS := $(PORTLIBS) $(LIBNX)

# FsLib and SDLLib are built as static libraries by their own Makefiles (patched
# to use libounce's switch2_rules), because both ship an error.hpp and building
# their sources here would resolve it to JKSV's own error.hpp.
FSLIB_DIR   := $(TOPDIR)/Libraries/FsLib/Switch/FsLib
SDLLIB_DIR  := $(TOPDIR)/Libraries/SDLLib/SDL
FSLIB       := $(FSLIB_DIR)/lib/libFsLib.a
SDLLIB      := $(SDLLIB_DIR)/lib/libSDL.a

LIBS := $(FSLIB) $(SDLLIB) \
        -lSDL2 -lSDL2_image -lfreetype -lharfbuzz -lwebp -lpng -ljpeg \
        -lminizip -ljson-c -ltinyxml2 -lcurl -lbz2 -lz \
        -lEGL -lglapi -ldrm_nouveau -lstdc++ -lpthread -lnx -lm

export OUTPUT    := $(TOPDIR)/$(TARGET)
export TOPDIR

export VPATH := $(foreach dir,$(SOURCES),$(TOPDIR)/$(dir))

export DEPSDIR := $(BUILD)

CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(TOPDIR)/$(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(TOPDIR)/$(dir)/*.cpp)))
SFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(TOPDIR)/$(dir)/*.s)))

ifeq ($(strip $(CPPFILES)),)
export LD := $(CC)
else
export LD := $(CXX)
endif

export OFILES_BIN :=
export OFILES_SRC := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export OFILES     := $(OFILES_SRC)
export HFILES_BIN :=

export INCLUDE := $(foreach dir,$(INCLUDES),-I$(TOPDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  -I$(BUILD)

export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

CFLAGS += $(INCLUDE)
CXXFLAGS = $(CFLAGS) -fno-rtti -fno-exceptions -std=c++23

export NROFLAGS += --icon=$(ICON) --nacp=$(OUTPUT).nacp --romfsdir=$(ROMFS)

ifeq ($(strip $(JKSV_SWITCH2_INNER)),)

#---------------------------------------------------------------------------------
# outer pass
#---------------------------------------------------------------------------------
.PHONY: all assets clean libs

all: assets libs $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(SELF) JKSV_SWITCH2_INNER=1

libs: $(FSLIB) $(SDLLIB)

FSLIB_SRCS  := $(wildcard $(FSLIB_DIR)/source/*.cpp) $(wildcard $(FSLIB_DIR)/include/*.hpp)
SDLLIB_SRCS := $(wildcard $(SDLLIB_DIR)/source/*.cpp) $(wildcard $(SDLLIB_DIR)/include/*.hpp)

# The upstream library Makefiles depend on their source *directories*, so an
# edited source never triggers a rebuild there. Removing the archive first makes
# their rule re-archive every object, and make recompiles the changed ones.
$(FSLIB): $(FSLIB_SRCS)
	@rm -f $@
	@$(MAKE) --no-print-directory -C $(FSLIB_DIR) -j$(shell nproc) lib/libFsLib.a

$(SDLLIB): $(SDLLIB_SRCS)
	@rm -f $@
	@$(MAKE) --no-print-directory -C $(SDLLIB_DIR) -j$(shell nproc) lib/libSDL.a

$(BUILD):
	@mkdir -p $(BUILD)

assets:
	@cd $(TOPDIR) && python3 ./Assets/compress_assets.py

clean:
	@echo clean ...
	@$(MAKE) -C $(FSLIB_DIR) clean
	@$(MAKE) -C $(SDLLIB_DIR) clean
	@rm -rf $(BUILD) $(TARGET).elf $(TARGET).nro $(TARGET).nacp $(TARGET).lst $(TARGET).map $(TOPDIR)/romfs/Text

else

#---------------------------------------------------------------------------------
# inner pass: compile and link, objects land in switch2/build
#---------------------------------------------------------------------------------
.PHONY: all

DEPENDS := $(OFILES:.o=.d)

all: $(OUTPUT).nro

$(OUTPUT).nro : $(OUTPUT).elf $(OUTPUT).nacp
$(OUTPUT).elf : $(OFILES) $(FSLIB) $(SDLLIB)
$(OFILES_SRC) : $(HFILES_BIN)

-include $(DEPENDS)

endif
