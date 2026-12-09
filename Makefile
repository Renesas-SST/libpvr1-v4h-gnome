# Build the two LD_PRELOAD shims in src/ into build/. No packaging.
#
#   make                                    # default toolchain names
#   . <sdk>/environment-setup-*             # Yocto SDK: its CC and STRIP are used
#   make PVR_LIBDIR=/usr/lib                # blob dir for the target image
#   make clean
#
# Both shims live in a private pvr/ directory on the target rather than the
# multiarch library directory: nothing links against them, the wrappers preload
# them by absolute path, and a library in the multiarch dir would need a SONAME.
CROSS   ?= aarch64-linux-gnu-gcc
ifneq ($(origin CC),default)
CROSS   := $(CC)
endif
STRIP   ?= aarch64-linux-gnu-strip

# -s: nothing here is debugged on the board, and an unstripped LD_PRELOAD shim
# is just dead weight in the image. -z relro -z now: these get preloaded into
# gnome-shell and Xwayland, so bind everything up front.
SHIMFLAGS = -shared -fPIC -O2 -s -Wl,-z,relro,-z,now

# Directory the shim strips from LD_LIBRARY_PATH in child processes. Empty
# keeps the default compiled into src/pvrshim.c.
PVR_LIBDIR ?=
ifneq ($(PVR_LIBDIR),)
SHIMFLAGS += -DPVR_DIR='"$(PVR_LIBDIR)"'
endif

BUILDDIR  = build
SHIM_SO   = $(BUILDDIR)/libpvr-gnome-shim.so
RVIZ_SO   = $(BUILDDIR)/librviz-nomsaa.so

.PHONY: all clean

all: $(SHIM_SO) $(RVIZ_SO)

$(BUILDDIR):
	mkdir -p $@

$(SHIM_SO): src/pvrshim.c | $(BUILDDIR)
	$(CROSS) $(SHIMFLAGS) -o $@ $< -ldl
	$(STRIP) --remove-section=.comment $@

$(RVIZ_SO): src/rviz_nomsaa.c | $(BUILDDIR)
	$(CROSS) $(SHIMFLAGS) -o $@ $< -ldl
	$(STRIP) --remove-section=.comment $@

clean:
	rm -rf $(BUILDDIR)
