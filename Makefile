# EchoDock - host tests and QNX 8.0 cross-build.
#
#   make host      build the portable simulator and tests on this machine
#   make test      run the host test suite
#   make qnx       cross-compile every QNX 8.0 target binary
#   make qnx-ham   also build the optional HAM guardian
#   make image     build a bootable QEMU image (SDP + QEMU host required)
#   make quality-sweep  print the image score across the search workspace
#   make clean

CC       ?= cc
QCC      ?= qcc
BUILD    ?= build
HOSTDIR  := $(BUILD)/host
QNXDIR   := $(BUILD)/qnx

WARN     := -Wall -Wextra -Wshadow -Wpointer-arith -Wstrict-prototypes -Werror
HOST_CFLAGS := -std=c11 -O2 -g $(WARN) -Iinclude
CORE_SRC := src/core/eg_control.c src/core/eg_image.c src/core/eg_ml.c \
            src/core/eg_plant.c src/core/eg_planner.c src/core/eg_safety.c \
            src/core/eg_stats.c

# Note: QNX_TARGET is already used by qnxsdp-env.sh for the target root path.
# Do not reuse it for the qcc compiler target; that silently produces
# "-V/Users/.../target/qnx".
QNX_COMPILER_TARGET ?= gcc_ntoaarch64le
QNX_CFLAGS := -V$(QNX_COMPILER_TARGET) -std=gnu11 -O2 -g $(WARN) -Iinclude
QNX_LDLIBS ?= -lm
QNX_PROGS  := probe_drv force_ctrl safety_sup scan_planner telemetry echodockctl
CORE_HDR   := $(wildcard include/*.h) $(wildcard src/core/*.h)

.PHONY: all host test qnx qnx-ham image quality-sweep ml-dataset clean

all: host

host: $(HOSTDIR)/eg_host $(HOSTDIR)/test_core $(HOSTDIR)/test_ipc

$(HOSTDIR)/eg_host: src/host/eg_host.c $(CORE_SRC) $(CORE_HDR)
	@mkdir -p $(HOSTDIR)
	$(CC) $(HOST_CFLAGS) -o $@ src/host/eg_host.c $(CORE_SRC) -lm

$(HOSTDIR)/test_core: tests/test_core.c $(CORE_SRC) $(CORE_HDR)
	@mkdir -p $(HOSTDIR)
	$(CC) $(HOST_CFLAGS) -Itests -o $@ tests/test_core.c $(CORE_SRC) -lm

$(HOSTDIR)/test_ipc: tests/test_ipc.c include/eg_ipc.h $(CORE_HDR)
	@mkdir -p $(HOSTDIR)
	$(CC) $(HOST_CFLAGS) -pthread -o $@ tests/test_ipc.c -lm

test: $(HOSTDIR)/test_core $(HOSTDIR)/test_ipc
	$(HOSTDIR)/test_core
	$(HOSTDIR)/test_ipc

qnx: $(addprefix $(QNXDIR)/,$(QNX_PROGS))

qnx-ham: qnx $(QNXDIR)/ham_guard

$(QNXDIR)/%: src/qnx/%.c $(CORE_SRC) $(CORE_HDR) src/qnx/eg_qnx.h
	@mkdir -p $(QNXDIR)
	$(QCC) $(QNX_CFLAGS) -o $@ $< $(CORE_SRC) $(QNX_LDLIBS)

$(QNXDIR)/ham_guard: src/qnx/ham_guard.c src/qnx/eg_qnx.h $(CORE_HDR)
	@mkdir -p $(QNXDIR)
	$(QCC) $(QNX_CFLAGS) -o $@ src/qnx/ham_guard.c $(QNX_LDLIBS) -lham

image: qnx
	scripts/build-qnx-image.sh

quality-sweep: $(HOSTDIR)/quality_sweep
	$(HOSTDIR)/quality_sweep

$(HOSTDIR)/quality_sweep: tests/quality_sweep.c $(CORE_SRC) $(CORE_HDR)
	@mkdir -p $(HOSTDIR)
	$(CC) $(HOST_CFLAGS) -o $@ tests/quality_sweep.c $(CORE_SRC) -lm

ml-dataset: $(HOSTDIR)/ml_dataset
	@mkdir -p evidence
	$(HOSTDIR)/ml_dataset 4000 > evidence/ml-vessel.csv
	@echo "wrote evidence/ml-vessel.csv"

$(HOSTDIR)/ml_dataset: tools/ml_dataset.c $(CORE_SRC) $(CORE_HDR)
	@mkdir -p $(HOSTDIR)
	$(CC) $(HOST_CFLAGS) -o $@ tools/ml_dataset.c $(CORE_SRC) -lm

clean:
	rm -rf $(BUILD)
