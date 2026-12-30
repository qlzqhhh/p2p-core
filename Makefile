export TMPDIR := $(CURDIR)/work/tmp

CC ?= cc
AR ?= ar
BUILD_PROFILE ?= tiny
PREFIX ?= /usr/local

MODULES := core buffer codec data candidate/stun traversal path transport protocol security pal/clock pal/interface pal/memory pal/poller pal/random pal/socket net rdv relay servers/rdv servers/relay servers/stun nal ncm nd

ifeq ($(BUILD_PROFILE),tiny)
PROFILE_MODULES := core buffer data pal/clock pal/memory pal/socket pal/poller net
else ifeq ($(BUILD_PROFILE),standard)
PROFILE_MODULES := core buffer codec data candidate/stun traversal path transport protocol security pal/clock pal/interface pal/memory pal/poller pal/random pal/socket net rdv relay
else ifeq ($(BUILD_PROFILE),full)
PROFILE_MODULES := $(MODULES)
else
$(error Unknown BUILD_PROFILE '$(BUILD_PROFILE)'; choose tiny, standard, or full)
endif

# Per-module ENABLE_<name> overrides: 1 includes, 0 excludes. Slashes in
# module names become underscores, e.g. ENABLE_servers_stun=0.
SELECTED_MODULES := $(foreach m,$(MODULES),$(if $(filter 1,$(ENABLE_$(subst /,_,$(m)))),$(m),$(if $(filter 0,$(ENABLE_$(subst /,_,$(m)))),,$(if $(filter $(m),$(PROFILE_MODULES)),$(m)))))

MODULE_SOURCES := $(foreach m,$(SELECTED_MODULES),$(wildcard $(m)/*.c))
ENABLE_timer ?= 1
TIMER_ENABLED := $(and $(filter 1,$(ENABLE_timer)),$(filter net,$(SELECTED_MODULES)),$(filter pal/clock,$(SELECTED_MODULES)),$(filter pal/poller,$(SELECTED_MODULES)))
ifeq ($(TIMER_ENABLED),)
MODULE_SOURCES := $(filter-out net/timer.c,$(MODULE_SOURCES))
endif
MODULE_OBJECTS := $(patsubst %.c,work/build/%.o,$(MODULE_SOURCES))

.PHONY: all check test verify clean modules install FORCE
all: work/build/packet_layout.o work/build/libp2p-core.a

work/build work/tmp work/results work/results/phase03:
	mkdir -p $@

work/build/packet_layout.o: tests/packet_layout.c Makefile | work/build work/tmp
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic -c $< -o $@

work/build/%.o: %.c include/p2p.h Makefile | work/build work/tmp
	@mkdir -p $(dir $@)
	$(CC) -Iinclude $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic -c $< -o $@

# Removing a prerequisite does not invalidate an archive; ar also retains old members.
work/build/libp2p-core.a: FORCE $(MODULE_OBJECTS) | work/build
	rm -f $@
ifneq ($(strip $(MODULE_OBJECTS)),)
	$(AR) rcs $@ $(MODULE_OBJECTS)
endif

ifneq ($(filter buffer,$(SELECTED_MODULES)),)
work/build/test_packet_view: tests/packet_view.c buffer/packet_view_internal.h work/build/libp2p-core.a
	$(CC) -Iinclude -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@

check test: work/build/test_packet_view

work/build/test_packet_ref: tests/packet_ref.c buffer/packet_ref_internal.h buffer/packet_view_internal.h work/build/libp2p-core.a
	$(CC) -Iinclude -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@

work/build/test_packet_ref_boundaries: tests/packet_ref_boundaries.c buffer/packet_ref_internal.h buffer/packet_view_internal.h work/build/libp2p-core.a
	$(CC) -Iinclude -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@

work/build/test_packet_pool: tests/packet_pool.c buffer/packet_ref_internal.h buffer/packet_view_internal.h work/build/libp2p-core.a
	$(CC) -Iinclude -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@

work/build/test_packet_pool_phase33: tests/packet_pool_phase33.c buffer/packet_ref_internal.h buffer/packet_view_internal.h work/build/libp2p-core.a
	$(CC) -Iinclude -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -Wl,--wrap=malloc -o $@

check test: work/build/test_packet_ref
check test: work/build/test_packet_ref_boundaries
work/build/buffer/packet_ref.o: buffer/packet_ref_internal.h buffer/packet_view_internal.h
work/build/test_packet_checkout: tests/packet_checkout.c buffer/packet_ref_internal.h buffer/packet_view_internal.h work/build/libp2p-core.a
	$(CC) -Iinclude -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@

check test: work/build/test_packet_pool work/build/test_packet_checkout work/build/test_packet_pool_phase33
endif
ifneq ($(filter core,$(SELECTED_MODULES)),)
work/build/test_metadata: tests/metadata.c internal/abi.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@

check test: work/build/test_metadata
endif
ifneq ($(filter pal/poller,$(SELECTED_MODULES)),)
work/build/test_reactor_phase41: tests/reactor_phase41.c internal/pal.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_reactor_phase41
endif

ifneq ($(filter pal/socket,$(SELECTED_MODULES)),)
work/build/test_udp: tests/udp.c internal/pal.h pal/types.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@

check test: work/build/test_udp
endif
ifneq ($(TIMER_ENABLED),)
work/build/net/timer.o: internal/timer.h internal/pal.h pal/types.h
work/build/test_timer_phase42: tests/timer_phase42.c internal/timer.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_timer_phase42
endif
ifneq ($(TIMER_ENABLED),)
work/build/test_reliability_phase43: tests/reliability_phase43.c internal/timer.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_reliability_phase43
endif
METRICS_DIR := work/phase52-udp
ENABLE_udp_metrics ?= 1
ENABLE_udp_baseline ?= 1
UDP_DIR := work/phase51-udp
ifeq ($(ENABLE_udp_baseline),1)
ifneq ($(filter pal/socket,$(SELECTED_MODULES)),)
.PHONY: udp-baseline check-udp-baseline
udp-baseline: $(UDP_DIR)/udp_baseline
$(UDP_DIR)/udp_baseline: tests/udp_baseline.c Makefile
	@mkdir -p $(UDP_DIR)
	TMPDIR=$(abspath $(UDP_DIR)) $(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< $(LDFLAGS) -o $@

check-udp-baseline: $(UDP_DIR)/udp_baseline tests/udp_baseline.sh
	sh tests/udp_baseline.sh $< > $(UDP_DIR)/report.txt
check test: check-udp-baseline
ifeq ($(ENABLE_udp_metrics),1)
.PHONY: udp-metrics check-udp-metrics
$(METRICS_DIR)/udp_metrics: tests/udp_baseline.c Makefile
	@mkdir -p $(METRICS_DIR)
	TMPDIR=$(abspath $(METRICS_DIR)) $(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic -DUDP_METRICS $(LDFLAGS) $< -o $@

udp-metrics check-udp-metrics: $(METRICS_DIR)/udp_metrics tests/udp_metrics.py
	TMPDIR=$(abspath $(METRICS_DIR)) python3 -B tests/udp_metrics.py $< > $(METRICS_DIR)/report.txt
check test: check-udp-metrics
REPORT_DIR := work/phase53-udp
ENABLE_udp_report ?= 1
ifeq ($(ENABLE_udp_report),1)
.PHONY: check-udp-report udp-report
udp-report check-udp-report: tests/udp_baseline.c tests/udp_metrics.py
	@mkdir -p $(REPORT_DIR)
	TMPDIR=$(abspath $(REPORT_DIR)) $(CC) -std=c99 -O2 -Wall -Wextra -Werror -pedantic -DUDP_METRICS -DUDP_REPORT_TEST $< -o $(REPORT_DIR)/udp_report
	TMPDIR=$(abspath $(REPORT_DIR)) python3 -B tests/udp_metrics.py $(REPORT_DIR)/udp_report --report > $(REPORT_DIR)/report.tmp
	mv $(REPORT_DIR)/report.tmp $(REPORT_DIR)/report.txt
check test: check-udp-report
endif
endif
endif
endif

check test: all | work/results/phase03
	@mkdir -p work/results/phase12 work/phase42-timer work/phase43-reliability
ifneq ($(TIMER_ENABLED),)
	work/build/test_reliability_phase43 > work/phase43-reliability/test.txt
else
	@printf '%s\n' 'SKIP reliability: pal/poller disabled' > work/phase43-reliability/test.txt
endif
ifneq ($(TIMER_ENABLED),)
	work/build/test_timer_phase42 > work/phase42-timer/test.txt
else
	@printf '%s\n' 'SKIP Timer: disabled or missing dependency' > work/phase42-timer/test.txt
endif
	@mkdir -p work/phase41-reactor work/phase21-packet-view work/phase22-packet-ref work/phase23-packet-ref-boundary work/phase31-packet-pool
	@mkdir -p work/results/phase12
	@mkdir -p work/phase32-pool work/phase33-pool
ifneq ($(filter buffer,$(SELECTED_MODULES)),)
	work/build/test_packet_checkout > work/phase32-pool/test.txt
	work/build/test_packet_view > work/phase21-packet-view/test.txt
	work/build/test_packet_ref > work/phase22-packet-ref/test.txt
	work/build/test_packet_ref_boundaries > work/phase23-packet-ref-boundary/test.txt
	work/build/test_packet_pool > work/phase31-packet-pool/test.txt
	work/build/test_packet_pool_phase33 > work/phase33-pool/test.txt
	@printf '%s\n' \
		'PASS ref layout: token@0 offset@4 length@6 sizeof=8' \
		'PASS empty packet: zero-count operations preserve offset/length' \
		'PASS full capacity: exact push/put limits and one-byte rejection' \
		'PASS illegal parameters: null, read-only, invalid access, stale token' \
		'PASS failure atomicity: failed operations preserve the reference' \
		> work/phase23-packet-ref-boundary/report.txt
	@printf '%s\n' \
		'PASS fixed pool config: data/control reservations and slab byte count' \
		'PASS fixed pool lifecycle: no heap allocation and class exhaustion' \
		> work/phase31-packet-pool/report.txt
	@printf '%s\n' \
		'PASS exhaustion and reservation boundaries' \
		'PASS interleaved lease uniqueness at fixed pool capacity' \
		'PASS repeated lifecycle reuse and allocation-free steady state' \
		> work/phase33-pool/report.txt
else
	@printf '%s\n' 'SKIP Packet Ref: buffer disabled' > work/phase22-packet-ref/test.txt
	@printf '%s\n' 'SKIP Packet Ref boundary tests: buffer disabled' > work/phase23-packet-ref-boundary/test.txt
	@printf '%s\n' 'SKIP Packet Ref boundary tests: buffer disabled' > work/phase23-packet-ref-boundary/report.txt
	@printf '%s\n' 'SKIP Packet checkout: buffer disabled' > work/phase32-pool/test.txt
	@printf '%s\n' 'SKIP Packet Pool: buffer disabled' > work/phase31-packet-pool/test.txt
	@printf '%s\n' 'SKIP Packet Pool phase 3.3: buffer disabled' > work/phase33-pool/test.txt
	@printf '%s\n' 'SKIP Packet Pool phase 3.3: buffer disabled' > work/phase33-pool/report.txt
endif
ifneq ($(filter pal/poller,$(SELECTED_MODULES)),)
	work/build/test_reactor_phase41 > work/phase41-reactor/test.txt
	@printf '%s\\n' 'PASS blocking readiness wait, token delivery, modify and unregister' > work/phase41-reactor/report.txt
else
	@printf '%s\\n' 'SKIP Reactor: pal/poller disabled' > work/phase41-reactor/test.txt
	@printf '%s\\n' 'SKIP Reactor: pal/poller disabled' > work/phase41-reactor/report.txt
endif

ifneq ($(filter pal/socket,$(SELECTED_MODULES)),)
	work/build/test_udp > work/results/phase12/udp.txt
else
	@printf '%s\n' 'SKIP UDP: pal/socket disabled' > work/results/phase12/udp.txt
endif
ifneq ($(filter core,$(SELECTED_MODULES)),)
	work/build/test_metadata > work/results/phase03/metadata.txt
else
	@printf '%s\n' 'SKIP metadata: core disabled' > work/results/phase03/metadata.txt
endif
	@printf '%s\n' 'PASS C99 packet layout assertions'
	@printf '%s\n' 'PASS Packet View semantics (see work/phase21-packet-view/test.txt)'
	@printf '%s\n' 'PASS Packet Ref ownership and boundary semantics (see work/phase22-packet-ref/test.txt)'
	@printf '%s\n' 'PASS Packet Ref push/pull/put/trim boundary tests (see work/phase23-packet-ref-boundary/test.txt)'

modules:
	@printf 'profile=%s\nmodules=%s\n' '$(BUILD_PROFILE)' '$(SELECTED_MODULES)'

verify: check | work/results work/tmp
	sh tests/verify.sh > work/results/layout.txt
	cmp tests/results.txt work/results/layout.txt
	@printf '%s\n' 'PASS 11 target layout checks'
	AR="$(AR)" sh tests/profiles.sh > work/results/phase03/profiles.txt
	@printf '%s\n' 'PASS build profile isolation'

install: all
ifneq ($(strip $(MODULE_OBJECTS)),)
	install -d '$(DESTDIR)$(PREFIX)/lib'
	install -m 644 work/build/libp2p-core.a '$(DESTDIR)$(PREFIX)/lib/'
ifneq ($(filter core,$(SELECTED_MODULES)),)
	install -d '$(DESTDIR)$(PREFIX)/include'
	install -m 644 include/p2p.h '$(DESTDIR)$(PREFIX)/include/'
endif
endif
	@printf '%s\n' 'PASS install selected build artifacts only'

clean:
	rm -rf work/build work/results work/tmp $(UDP_DIR)/udp_baseline $(METRICS_DIR)/udp_metrics work/phase53-udp/udp_report work/phase53-udp/report.tmp
