# Host tools for the Jazz Jackrabbit 3DO port (not shipped on disc).
#
#   make            -- build tools/psm2wav against pinned MIT-licensed libxmp
#   make libxmp     -- acquire only if absent, then build the pinned revision
#   make stereo-dsp -- emit/validate the authored original-Opera packet sampler
#
# The 3DO cross build is driven by the repo-root Makefile; this file only
# builds host-side asset pipelines.

# Existing source checkouts are never fetched, reset or overwritten.
# This is the reviewed 4.7.2 source, not the unrelated installed system library.
LIBXMP_REV   = a13276d27feabcf9ee4f982913f718ee05a65cb7
LIBXMP_DIR   = host/libxmp
LIBXMP_BUILD = host/libxmp-build
LIBXMP_INC   = $(LIBXMP_DIR)/include
LIBXMP_LIB   = $(LIBXMP_BUILD)/libxmp.a

CFLAGS  = -O2 -Wall -Wextra -std=c99 -I$(LIBXMP_INC)
LDLIBS  = $(LIBXMP_LIB) -lm

STEREO_DSP = ../build/authored-dsp/fixeddualmono.dsp

.PHONY: all clean distclean libxmp check-libxmp stereo-dsp

all: psm2wav

psm2wav: psm2wav.c $(LIBXMP_LIB) | check-libxmp
	$(CC) $(CFLAGS) -o $@ psm2wav.c $(LDLIBS)

# Requires the user's SDK for the immutable fixedmono ABI round-trip admission.
# The authored output is separate from the SDK and copied only into owned stages.
stereo-dsp:
	python3 stereo_dsp.py emit $(STEREO_DSP)

$(LIBXMP_DIR)/.git:
	@test ! -e $(LIBXMP_DIR) || \
		{ echo "Refusing to replace existing $(LIBXMP_DIR)" >&2; exit 1; }
	git clone --no-checkout https://github.com/libxmp/libxmp.git $(LIBXMP_DIR)
	git -C $(LIBXMP_DIR) checkout --detach $(LIBXMP_REV)

check-libxmp: $(LIBXMP_DIR)/.git
	@test "$$(git -C $(LIBXMP_DIR) rev-parse HEAD)" = "$(LIBXMP_REV)" || \
		{ echo "libxmp must be $(LIBXMP_REV); existing checkout left untouched" >&2; exit 1; }
	@git -C $(LIBXMP_DIR) diff --quiet HEAD -- || \
		{ echo "libxmp has local changes; existing checkout left untouched" >&2; exit 1; }

$(LIBXMP_LIB): | check-libxmp
	cmake -S $(LIBXMP_DIR) -B $(LIBXMP_BUILD) \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED=OFF -DBUILD_STATIC=ON
	cmake --build $(LIBXMP_BUILD) --target xmp_static

libxmp: check-libxmp
	cmake -S $(LIBXMP_DIR) -B $(LIBXMP_BUILD) \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED=OFF -DBUILD_STATIC=ON
	cmake --build $(LIBXMP_BUILD) --target xmp_static

clean:
	rm -f psm2wav

distclean: clean
	rm -rf host/libxmp-build
