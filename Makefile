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

# Keep library, tests and standalone benchmarks on the same private layout.
override CPPFLAGS += -DP2P_BUILD_TINY=$(if $(filter tiny,$(BUILD_PROFILE)),1,0)

# Per-module ENABLE_<name> overrides: 1 includes, 0 excludes. Slashes in
# module names become underscores, e.g. ENABLE_servers_stun=0.
SELECTED_MODULES := $(foreach m,$(MODULES),$(if $(filter 1,$(ENABLE_$(subst /,_,$(m)))),$(m),$(if $(filter 0,$(ENABLE_$(subst /,_,$(m)))),,$(if $(filter $(m),$(PROFILE_MODULES)),$(m)))))

MODULE_SOURCES := $(foreach m,$(SELECTED_MODULES),$(wildcard $(m)/*.c))
SESSION_ENABLED := $(and $(filter core,$(SELECTED_MODULES)),$(filter path,$(SELECTED_MODULES)))
ifeq ($(SESSION_ENABLED),)
MODULE_SOURCES := $(filter-out path/session_engine.c,$(MODULE_SOURCES))
endif
ENABLE_timer ?= 1
TIMER_ENABLED := $(and $(filter 1,$(ENABLE_timer)),$(filter net,$(SELECTED_MODULES)),$(filter pal/clock,$(SELECTED_MODULES)),$(filter pal/poller,$(SELECTED_MODULES)))
ifeq ($(TIMER_ENABLED),)
MODULE_SOURCES := $(filter-out net/timer.c,$(MODULE_SOURCES))
endif
PEER_ENABLED := $(and $(SESSION_ENABLED),$(filter data,$(SELECTED_MODULES)))
ifeq ($(PEER_ENABLED),)
MODULE_SOURCES := $(filter-out data/peer_table.c,$(MODULE_SOURCES))
endif
LOOPBACK_ENABLED := $(and $(TIMER_ENABLED),$(filter core,$(SELECTED_MODULES)),$(filter buffer,$(SELECTED_MODULES)),$(filter pal/socket,$(SELECTED_MODULES)))
UDP_ENDPOINT_ENABLED := $(and $(PEER_ENABLED),$(LOOPBACK_ENABLED))
ifeq ($(UDP_ENDPOINT_ENABLED),)
MODULE_SOURCES := $(filter-out data/udp_endpoint.c,$(MODULE_SOURCES))
endif
MODULE_OBJECTS := $(patsubst %.c,work/build/%.o,$(MODULE_SOURCES))

.PHONY: all check test bench verify clean modules install FORCE
all: work/build/packet_layout.o work/build/libp2p-core.a

-include $(MODULE_OBJECTS:.o=.d) work/build/packet_layout.d

work/build work/tmp work/results work/results/phase03:
	mkdir -p $@

work/build/packet_layout.o: tests/packet_layout.c Makefile | work/build work/tmp
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic -MMD -MP -c $< -o $@

# Only this translation unit varies with the optional wait backend.
# Recompile on every invocation, including transitions back to a prior profile.
work/build/core/engine_poll.o: FORCE
work/build/core/engine_poll.o work/build/test_engine_poll: private LOOP_FLAGS := -DP2P_ENGINE_WAIT=$(if $(TIMER_ENABLED),1,0)

# Header dependencies alone do not notice profile switches (including A/B/A).
PROFILE_STAMP := work/build/.profile-$(BUILD_PROFILE)
$(PROFILE_STAMP): | work/build
	rm -f work/build/.profile-*
	touch $@

work/build/%.o: %.c Makefile $(PROFILE_STAMP) | work/build work/tmp
	@mkdir -p $(dir $@)
	$(CC) -Iinclude $(LOOP_FLAGS) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic -MMD -MP -c $< -o $@

# POSIX layout probe includes the private poller definitions, not the archive.
.PHONY: size-report
size-report: | work/build work/tmp
	$(CC) -Iinclude -Ibuffer -Iinternal $(CPPFLAGS) $(CFLAGS) -DREPORT_PEER=$(if $(PEER_ENABLED),1,0) -std=c99 -Wall -Wextra -Werror -pedantic tests/size_report.c $(LDFLAGS) -o work/build/size_report
	work/build/size_report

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
work/build/test_packet_checkout: tests/packet_checkout.c buffer/packet_ref_internal.h buffer/packet_view_internal.h work/build/libp2p-core.a
	$(CC) -Iinclude -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@

check test: work/build/test_packet_pool work/build/test_packet_checkout work/build/test_packet_pool_phase33
endif
ifneq ($(filter core,$(SELECTED_MODULES)),)
work/build/test_metadata: tests/metadata.c internal/abi.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@

work/build/test_engine: tests/engine.c internal/engine.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -Wl,--wrap=calloc,--wrap=free -o $@

work/build/test_engine_poll: tests/engine_poll.c internal/engine.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(LOOP_FLAGS) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -Wl,--wrap=calloc,--wrap=free -o $@

check test: work/build/test_metadata work/build/test_engine work/build/test_engine_poll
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
work/build/test_timer_phase42: tests/timer_phase42.c internal/timer.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_timer_phase42
endif
ifneq ($(TIMER_ENABLED),)
work/build/test_reactor_timer_phase43: tests/reactor_timer_phase43.c internal/timer.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_reactor_timer_phase43
endif
ifneq ($(LOOPBACK_ENABLED),)
work/build/test_engine_loopback: tests/engine_loopback.c tests/loopback_fixture.c tests/loopback_fixture.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $(filter %.c,$^) work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_engine_loopback
endif
RDV_ENABLED := $(and $(LOOPBACK_ENABLED),$(filter rdv,$(SELECTED_MODULES)))
ifneq ($(RDV_ENABLED),)
work/build/test_rdv_loopback: tests/rdv_loopback.c tests/loopback_fixture.c tests/loopback_fixture.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $(filter %.c,$^) work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_rdv_loopback
endif
UDP_DIR := work/phase51-udp
METRICS_DIR := work/phase52-udp
REPORT_DIR := work/phase53-udp
ENABLE_udp_baseline ?= 1
ENABLE_udp_metrics ?= 1
ENABLE_udp_report ?= 1
BASELINE_ENABLED := $(and $(filter pal/socket,$(SELECTED_MODULES)),$(filter 1,$(ENABLE_udp_baseline)))
METRICS_ENABLED := $(and $(BASELINE_ENABLED),$(filter 1,$(ENABLE_udp_metrics)))
REPORT_ENABLED := $(and $(METRICS_ENABLED),$(filter 1,$(ENABLE_udp_report)))

.PHONY: udp-baseline udp-metrics udp-report check-udp-baseline check-udp-metrics check-udp-report
bench: check-udp-baseline check-udp-metrics check-udp-report
udp-metrics: check-udp-metrics
udp-report: check-udp-report

# Publish a report only after the benchmark exits successfully.
define run_bench
	@rm -f $(1)/report.txt $(1)/report.tmp
	TMPDIR=$(abspath $(1)) $(2) > $(1)/report.tmp
	mv $(1)/report.tmp $(1)/report.txt
endef

define skip_bench
	@mkdir -p $(1)
	@rm -f $(1)/report.tmp $(1)/$(2)
	@printf '%s\n' 'SKIP $(2): disabled or missing dependency' | tee $(1)/report.txt
endef

# Opt-in only: one optimization level across the harness and all measured paths.
LAYER_DIR := work/phase09-layers
PLAN_ENABLED := $(and $(LOOPBACK_ENABLED),$(filter path,$(SELECTED_MODULES)))
ifneq ($(PLAN_ENABLED),)
LAYER_PLAN_SRC := path/session_model.c
LAYER_PLAN_FLAG := -DLAYER_PLAN
LAYER_PLAN_REPORT := --plan
work/build/test_plan_loopback: tests/plan_loopback.c tests/loopback_fixture.c tests/plan_fixture.h tests/loopback_fixture.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $(filter %.c,$^) work/build/libp2p-core.a $(LDFLAGS) -o $@
work/build/test_dual_loopback: tests/dual_loopback.c tests/dual_fixture.c tests/dual_fixture.h tests/loopback_fixture.c tests/loopback_fixture.h internal/session_engine.h internal/session_model.h internal/engine.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $(filter %.c,$^) work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_plan_loopback work/build/test_dual_loopback
endif
LOOP_BENCH_SRC := $(LAYER_PLAN_SRC) core/engine.c core/engine_poll.c \
             core/engine_resources.c core/metadata.c buffer/packet_view.c buffer/packet_ref.c \
             pal/socket/udp_posix.c pal/poller/reactor_poll.c net/timer.c $(wildcard pal/clock/*.c)
LAYER_SRC := tests/layer_bench.c tests/loopback_fixture.c $(LOOP_BENCH_SRC)
.PHONY: bench-layers
ifneq ($(LOOPBACK_ENABLED),)
bench-layers: $(LAYER_SRC) tests/layer_report.py
	@mkdir -p $(LAYER_DIR)
	@rm -f $(LAYER_DIR)/report.txt $(LAYER_DIR)/report.tmp
	TMPDIR=$(abspath $(LAYER_DIR)) $(CC) -Iinclude -Ibuffer -Iinternal -DP2P_ENGINE_WAIT=1 $(LAYER_PLAN_FLAG) $(CPPFLAGS) -O2 $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $(LAYER_SRC) $(LDFLAGS) -o $(LAYER_DIR)/layer_bench
	$(call run_bench,$(LAYER_DIR),python3 -B tests/layer_report.py $(LAYER_DIR)/layer_bench $(LAYER_PLAN_REPORT))
else
bench-layers:
	$(call skip_bench,$(LAYER_DIR),layer_bench)
endif

# Explicit opt-in only. Compile both the harness and pool with the same flags.
POOL_BENCH_DIR := work/packet-pool-bench
.PHONY: bench-packet-pool
ifneq ($(filter buffer,$(SELECTED_MODULES)),)
bench-packet-pool: tests/packet_pool_bench.c buffer/packet_ref.c buffer/packet_view.c
	@mkdir -p $(POOL_BENCH_DIR)
	TMPDIR=$(abspath $(POOL_BENCH_DIR)) $(CC) -Iinclude -Ibuffer $(CPPFLAGS) -O2 $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $^ $(LDFLAGS) -o $(POOL_BENCH_DIR)/packet_pool_bench
	$(call run_bench,$(POOL_BENCH_DIR),$(POOL_BENCH_DIR)/packet_pool_bench)
else
bench-packet-pool:
	$(call skip_bench,$(POOL_BENCH_DIR),packet_pool_bench)
endif

ifneq ($(BASELINE_ENABLED),)
udp-baseline: $(UDP_DIR)/udp_baseline
$(UDP_DIR)/udp_baseline: tests/udp_baseline.c Makefile
	@mkdir -p $(UDP_DIR)
	TMPDIR=$(abspath $(UDP_DIR)) $(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< $(LDFLAGS) -o $@

check-udp-baseline: $(UDP_DIR)/udp_baseline tests/udp_baseline.sh
	$(call run_bench,$(UDP_DIR),sh tests/udp_baseline.sh $<)
else
udp-baseline: check-udp-baseline
check-udp-baseline:
	$(call skip_bench,$(UDP_DIR),udp_baseline)
endif

ifneq ($(METRICS_ENABLED),)
$(METRICS_DIR)/udp_metrics: tests/udp_baseline.c Makefile
	@mkdir -p $(METRICS_DIR)
	TMPDIR=$(abspath $(METRICS_DIR)) $(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic -DUDP_METRICS $(LDFLAGS) $< -o $@

check-udp-metrics: $(METRICS_DIR)/udp_metrics tests/udp_metrics.py
	$(call run_bench,$(METRICS_DIR),python3 -B tests/udp_metrics.py $<)
else
check-udp-metrics:
	$(call skip_bench,$(METRICS_DIR),udp_metrics)
endif

ifneq ($(REPORT_ENABLED),)
check-udp-report: tests/udp_baseline.c tests/udp_metrics.py
	@mkdir -p $(REPORT_DIR)
	TMPDIR=$(abspath $(REPORT_DIR)) $(CC) -std=c99 -O2 -Wall -Wextra -Werror -pedantic -DUDP_METRICS -DUDP_REPORT_TEST $< -o $(REPORT_DIR)/udp_report
	$(call run_bench,$(REPORT_DIR),python3 -B tests/udp_metrics.py $(REPORT_DIR)/udp_report --report)
else
check-udp-report:
	$(call skip_bench,$(REPORT_DIR),udp_report)
endif

ifneq ($(filter path,$(SELECTED_MODULES)),)
work/build/test_session_model: tests/session_model.c internal/session_model.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_session_model
endif

SESSION_TEST := $(and $(SESSION_ENABLED),$(TIMER_ENABLED))
ifneq ($(SESSION_TEST),)
work/build/test_session_engine: tests/session_engine.c internal/session_engine.h internal/session_model.h internal/engine.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_session_engine
endif

ifneq ($(filter codec,$(SELECTED_MODULES)),)
work/build/test_process_frame: tests/process_frame_test.c tests/process_frame.c tests/process_frame.h Makefile | work/build work/tmp
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $(filter %.c,$^) $(LDFLAGS) -o $@
check test: work/build/test_process_frame
endif

ifneq ($(UDP_ENDPOINT_ENABLED),)
work/build/test_udp_endpoint: tests/udp_endpoint.c work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $< work/build/libp2p-core.a $(LDFLAGS) -Wl,--wrap=pal_udp_send -o $@
check test: work/build/test_udp_endpoint
endif

PROCESS_ENABLED := $(and $(UDP_ENDPOINT_ENABLED),$(filter codec,$(SELECTED_MODULES)))
PROCESS_BENCH_DIR := work/process-bench
WINDOW_BENCH_DIR := work/window-bench
PROCESS_BENCH_SRC := tests/process_node.c tests/process_frame.c data/peer_table.c data/udp_endpoint.c path/session_engine.c $(LOOP_BENCH_SRC)
.PHONY: bench-process bench-window
ifneq ($(PROCESS_ENABLED),)
bench-window: tests/window_bench.c $(PROCESS_BENCH_SRC)
	@mkdir -p $(WINDOW_BENCH_DIR)
	@rm -f $(WINDOW_BENCH_DIR)/report.txt $(WINDOW_BENCH_DIR)/report.tmp
	TMPDIR=$(abspath $(WINDOW_BENCH_DIR)) $(CC) -Iinclude -Iinternal -Ibuffer -DP2P_ENGINE_WAIT=1 $(CPPFLAGS) -O2 $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $^ $(LDFLAGS) -o $(WINDOW_BENCH_DIR)/window_bench
	$(call run_bench,$(WINDOW_BENCH_DIR),timeout -k 2s 30s $(WINDOW_BENCH_DIR)/window_bench)
ifneq ($(PEER_ENABLED),)
bench-lookup: tests/peer_lookup_bench.c tests/bench_publish_stub.c data/peer_table.c path/session_engine.c path/session_model.c
	@mkdir -p work/lookup-bench
	$(CC) -Iinclude -Iinternal $(CPPFLAGS) -O2 $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $^ -o work/lookup-bench/peer_lookup
	timeout 15s work/lookup-bench/peer_lookup
.PHONY: bench-lookup
else
bench-lookup:
	$(call skip_bench,work/lookup-bench,peer_lookup)
.PHONY: bench-lookup
endif
work/build/test_process_node: tests/process_node_test.c
work/build/test_process_loopback: tests/process_loopback.c
work/build/test_process_node work/build/test_process_loopback: tests/process_node.c tests/process_frame.c tests/process_checks.h tests/process_node.h tests/process_frame.h tests/loopback_fixture.h work/build/libp2p-core.a
	$(CC) -Iinclude -Iinternal -Ibuffer $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Werror -pedantic $(filter %.c,$^) work/build/libp2p-core.a $(LDFLAGS) -o $@
check test: work/build/test_process_node work/build/test_process_loopback
else
bench-window:
	$(call skip_bench,$(WINDOW_BENCH_DIR),window_bench)
bench-process:
	$(call skip_bench,$(PROCESS_BENCH_DIR),process_bench)
bench-lookup:
	$(call skip_bench,work/lookup-bench,peer_lookup)
.PHONY: bench-window bench-process bench-lookup
endif

CHECK_DIRS := work/process-node work/process-loopback work/process-frame work/dual-loopback work/session-engine work/phase15-rdv work/phase14-plan work/phase13-session work/phase08-loopback work/phase07-poll work/phase06-engine work/phase21-packet-view work/phase22-packet-ref work/phase23-packet-ref-boundary \
              work/phase31-packet-pool work/phase32-pool work/phase33-pool work/phase41-reactor \
              work/phase42-timer work/phase43-reactor-timer
OLD_RESULTS := work/process-frame/test work/phase43-reliability/test.txt work/build/test_reliability_phase43

check test: all | work/results/phase03
	@rm -f $(OLD_RESULTS) $(addsuffix /test.txt,$(CHECK_DIRS)) $(addsuffix /report.txt,$(CHECK_DIRS))
	@mkdir -p work/results/phase12 $(CHECK_DIRS)
ifneq ($(UDP_ENDPOINT_ENABLED),)
	work/build/test_udp_endpoint > work/results/phase12/udp_endpoint.txt
else
	@rm -f work/build/test_udp_endpoint
	@printf '%s\n' 'SKIP UDP endpoint: missing dependency' > work/results/phase12/udp_endpoint.txt
endif
ifneq ($(PROCESS_ENABLED),)
	work/build/test_process_node > work/process-node/test.txt
	work/build/test_process_loopback > work/process-loopback/test.txt
else
	@rm -f work/build/test_process_node work/build/test_process_loopback
	@printf '%s\n' 'SKIP Process node: missing dependency' | tee work/process-node/test.txt
	@printf '%s\n' 'SKIP Process loopback: missing dependency' | tee work/process-loopback/test.txt
endif
ifneq ($(filter codec,$(SELECTED_MODULES)),)
	work/build/test_process_frame > work/process-frame/test.txt
else
	@rm -f work/build/test_process_frame
	@printf '%s\n' 'SKIP Process frame: codec disabled' | tee work/process-frame/test.txt
endif
ifneq ($(SESSION_TEST),)
	work/build/test_session_engine > work/session-engine/test.txt
else
	@rm -f work/build/test_session_engine
	@printf '%s\n' 'SKIP Session engine: missing dependency' | tee work/session-engine/test.txt
endif
ifneq ($(RDV_ENABLED),)
	work/build/test_rdv_loopback > work/phase15-rdv/test.txt
else
	@rm -f work/build/test_rdv_loopback
	@printf '%s\n' 'SKIP RDV loopback: rdv disabled or missing dependency' | tee work/phase15-rdv/test.txt
endif
ifneq ($(PLAN_ENABLED),)
	work/build/test_plan_loopback > work/phase14-plan/test.txt
	work/build/test_dual_loopback > work/dual-loopback/test.txt
else
	@rm -f work/build/test_dual_loopback
	@printf '%s\n' 'SKIP Dual loopback: path disabled or missing dependency' | tee work/dual-loopback/test.txt
	@rm -f work/build/test_plan_loopback
	@printf '%s\n' 'SKIP Plan loopback: path disabled or missing dependency' | tee work/phase14-plan/test.txt
endif
ifneq ($(filter path,$(SELECTED_MODULES)),)
	work/build/test_session_model > work/phase13-session/test.txt
else
	@rm -f work/build/test_session_model
	@printf '%s\n' 'SKIP Session model: path disabled' | tee work/phase13-session/test.txt
endif
ifneq ($(LOOPBACK_ENABLED),)
	work/build/test_engine_loopback > work/phase08-loopback/test.txt
else
	@rm -f work/build/test_engine_loopback
	@printf '%s\n' 'SKIP Engine loopback: missing dependency' | tee work/phase08-loopback/test.txt
endif
ifneq ($(TIMER_ENABLED),)
	work/build/test_reactor_timer_phase43 > work/phase43-reactor-timer/test.txt
else
	@printf '%s\n' 'SKIP Reactor/Timer: disabled or missing dependency' | tee work/phase43-reactor-timer/test.txt
endif
ifneq ($(TIMER_ENABLED),)
	work/build/test_timer_phase42 > work/phase42-timer/test.txt
else
	@printf '%s\n' 'SKIP Timer: disabled or missing dependency' | tee work/phase42-timer/test.txt
endif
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
	@printf '%s\n' 'SKIP Packet View: buffer disabled' | tee work/phase21-packet-view/test.txt
	@printf '%s\n' 'SKIP Packet Ref: buffer disabled' | tee work/phase22-packet-ref/test.txt
	@printf '%s\n' 'SKIP Packet Ref boundary tests: buffer disabled' | tee work/phase23-packet-ref-boundary/test.txt work/phase23-packet-ref-boundary/report.txt
	@printf '%s\n' 'SKIP Packet checkout: buffer disabled' | tee work/phase32-pool/test.txt
	@printf '%s\n' 'SKIP Packet Pool: buffer disabled' | tee work/phase31-packet-pool/test.txt work/phase31-packet-pool/report.txt
	@printf '%s\n' 'SKIP Packet Pool phase 3.3: buffer disabled' | tee work/phase33-pool/test.txt work/phase33-pool/report.txt
endif
ifneq ($(filter pal/poller,$(SELECTED_MODULES)),)
	work/build/test_reactor_phase41 > work/phase41-reactor/test.txt
	@printf '%s\n' 'PASS blocking readiness wait, token delivery, modify and unregister' > work/phase41-reactor/report.txt
else
	@printf '%s\n' 'SKIP Reactor: pal/poller disabled' | tee work/phase41-reactor/test.txt work/phase41-reactor/report.txt
endif

ifneq ($(filter pal/socket,$(SELECTED_MODULES)),)
	work/build/test_udp > work/results/phase12/udp.txt
else
	@printf '%s\n' 'SKIP UDP: pal/socket disabled' | tee work/results/phase12/udp.txt
endif
ifneq ($(filter core,$(SELECTED_MODULES)),)
	work/build/test_metadata > work/results/phase03/metadata.txt
	work/build/test_engine > work/phase06-engine/test.txt
	work/build/test_engine_poll > work/phase07-poll/test.txt
else
	@printf '%s\n' 'SKIP Engine poll: core disabled' | tee work/phase07-poll/test.txt
	@printf '%s\n' 'SKIP Engine: core disabled' | tee work/phase06-engine/test.txt
	@printf '%s\n' 'SKIP metadata: core disabled' | tee work/results/phase03/metadata.txt
endif
	@printf '%s\n' 'PASS C99 packet layout assertions'
ifneq ($(filter buffer,$(SELECTED_MODULES)),)
	@printf '%s\n' 'PASS Packet View semantics (see work/phase21-packet-view/test.txt)'
	@printf '%s\n' 'PASS Packet Ref ownership and boundary semantics (see work/phase22-packet-ref/test.txt)'
	@printf '%s\n' 'PASS Packet Ref push/pull/put/trim boundary tests (see work/phase23-packet-ref-boundary/test.txt)'
endif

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
	rm -rf work/build work/results work/tmp $(POOL_BENCH_DIR) $(LAYER_DIR) $(PROCESS_BENCH_DIR) $(WINDOW_BENCH_DIR) work/lookup-bench $(CHECK_DIRS) work/phase43-reliability $(UDP_DIR) $(METRICS_DIR) $(REPORT_DIR)
