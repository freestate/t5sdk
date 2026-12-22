# Host unit-test harness for t5sdk.
#
# Each test #includes a production .c file (with a host stub for the one
# hardware function it touches) so we run the real logic, not a copy.
# The stub tree is the ONLY include path, and sdkconfig.h is force-included
# exactly as ESP-IDF does, so every header resolves to a host stub and
# CONFIG_* defaults are always visible.
# shellcheck disable=SC2034,SC2068,SC2170,SC2276,SC2285  # Makefile, not shell

ROOT   := $(abspath ../..)
STUBS  := $(abspath stubs)
BUILD  := $(abspath build)

TESTS  := test_rtc test_kbd test_net test_display test_tab5 test_power test_storage_nvs test_storage_flash test_sd_manage
BINS   := $(addprefix $(BUILD)/,$(TESTS))

INCLUDES := -I$(ROOT)/tests/host -I$(STUBS)

CC      ?= cc
CFLAGS  ?= -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O0 -g
CFLAGS  += -include $(STUBS)/sdkconfig.h
CFLAGS  += $(INCLUDES)

.PHONY: all test clean
all: test

test: $(BINS)
	@echo "==== running host unit tests ===="
	@fail=0; for b in $(BINS); do \
		echo "-- $$b"; "$$b" || fail=1; \
	done; \
	if [ $$fail -ne 0 ]; then echo "HOST TESTS FAILED"; exit 1; fi; \
	echo "ALL HOST TESTS PASSED"

# One translation unit per test (it #includes the production .c). -MMD -MP writes the
# full list of files it read (production sources and stubs) next to the binary, so
# editing any of them rebuilds the test; a stale binary can no longer be re-run.
$(BUILD)/%: %.c mini_test.h Makefile | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -MF $@.d -o $@ $<

-include $(BINS:=.d)

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -f $(BINS) $(BINS:=.d)
