#include "s3k.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>

#define ROOT_RAM_CAP 0U
#define BENCH_BASE 0x80020000U
#define BENCH_REGION_SIZE 0x1000U
#define BENCH_STRIDE 0x1000U
#ifndef BENCH_WARMUP
#define BENCH_WARMUP 3U
#endif

#ifndef BENCH_SAMPLES
#define BENCH_SAMPLES 10U
#endif

#ifndef BENCH_MAX_DESCENDANTS
#define BENCH_MAX_DESCENDANTS 0U
#endif

typedef int (*build_tree_fn_t)(s3k_index_t root, unsigned descendants);

typedef struct cycle_stats {
	uint64_t min;
	uint64_t max;
	uint64_t sum;
} cycle_stats_t;

typedef struct call_stats {
	unsigned min;
	unsigned max;
	unsigned sum;
} call_stats_t;

typedef struct bench_result {
	uint64_t derive_cycles;
	uint64_t revoke_cycles;
	unsigned revoke_calls;
	int status;
} bench_result_t;

typedef struct bench_summary {
	cycle_stats_t derive;
	cycle_stats_t revoke;
	call_stats_t revoke_calls;
	int status;
} bench_summary_t;

static uint64_t rdcycle(void)
{
	s3k_word_t cycle;
	__asm__ volatile("rdcycle %0" : "=r"(cycle));
	return cycle;
}

static const char *err_name(int err)
{
	switch (err) {
	case S3K_SUCCESS:
		return "S3K_SUCCESS";
	case S3K_ERR_INVARG:
		return "S3K_ERR_INVARG";
	case S3K_ERR_INVACC:
		return "S3K_ERR_INVACC";
	case S3K_ERR_INVIDX:
		return "S3K_ERR_INVIDX";
	case S3K_ERR_INVDRV:
		return "S3K_ERR_INVDRV";
	case S3K_ERR_BADCAP:
		return "S3K_ERR_BADCAP";
	case S3K_ERR_SLOTUSE:
		return "S3K_ERR_SLOTUSE";
	case S3K_ERR_BADADDR:
		return "S3K_ERR_BADADDR";
	case S3K_ERR_BADPERM:
		return "S3K_ERR_BADPERM";
	default:
		return "S3K_ERR_UNKNOWN";
	}
}

static void cycle_stats_init(cycle_stats_t *stats)
{
	stats->min = UINT64_MAX;
	stats->max = 0;
	stats->sum = 0;
}

static void cycle_stats_update(cycle_stats_t *stats, uint64_t value)
{
	if (value < stats->min) {
		stats->min = value;
	}
	if (value > stats->max) {
		stats->max = value;
	}
	stats->sum += value;
}

static void call_stats_init(call_stats_t *stats)
{
	stats->min = UINT32_MAX;
	stats->max = 0;
	stats->sum = 0;
}

static void call_stats_update(call_stats_t *stats, unsigned value)
{
	if (value < stats->min) {
		stats->min = value;
	}
	if (value > stats->max) {
		stats->max = value;
	}
	stats->sum += value;
}

static uint64_t cycle_stats_avg(const cycle_stats_t *stats)
{
	return stats->sum / BENCH_SAMPLES;
}

static unsigned call_stats_avg(const call_stats_t *stats)
{
	return stats->sum / BENCH_SAMPLES;
}

static int revoke_until_done(s3k_index_t root, unsigned *calls)
{
	int remaining;

	*calls = 0;
	do {
		remaining = s3k_uclb_revoke(root);
		if (remaining < 0) {
			return remaining;
		}
		++(*calls);
	} while (remaining != 0);

	return S3K_SUCCESS;
}

static int build_flat_tree(s3k_index_t root, unsigned descendants)
{
	for (unsigned i = 0; i < descendants; ++i) {
		s3k_mem_addr_t base = BENCH_BASE + (s3k_mem_addr_t)(i * BENCH_STRIDE);
		int idx = s3k_mem_derive(root, 1, S3K_MEM_PERM_RW, base, BENCH_REGION_SIZE);
		if (idx < 0) {
			return idx;
		}
	}

	return S3K_SUCCESS;
}

static int build_chain_tree(s3k_index_t root, unsigned descendants)
{
	s3k_index_t parent = root;

	for (unsigned level = descendants; level > 0; --level) {
		int idx = s3k_mem_derive(parent, (s3k_fuel_t)level, S3K_MEM_PERM_RW, BENCH_BASE, BENCH_REGION_SIZE);
		if (idx < 0) {
			return idx;
		}
		parent = (s3k_index_t)idx;
	}

	return S3K_SUCCESS;
}

static bench_result_t run_bench(build_tree_fn_t build_tree, s3k_index_t root, unsigned descendants)
{
	bench_result_t result = {};
	uint64_t start;
	int err;

	start = rdcycle();
	err = build_tree(root, descendants);
	result.derive_cycles = rdcycle() - start;
	if (err < 0) {
		result.status = err;
		(void)revoke_until_done(root, &result.revoke_calls);
		return result;
	}

	start = rdcycle();
	err = revoke_until_done(root, &result.revoke_calls);
	result.revoke_cycles = rdcycle() - start;
	result.status = err;
	return result;
}

static bench_summary_t benchmark_one_size(build_tree_fn_t build_tree, s3k_index_t root, unsigned descendants)
{
	bench_summary_t summary = {};

	cycle_stats_init(&summary.derive);
	cycle_stats_init(&summary.revoke);
	call_stats_init(&summary.revoke_calls);
	summary.status = S3K_SUCCESS;

	for (unsigned warmup = 0; warmup < BENCH_WARMUP; ++warmup) {
		bench_result_t warm = run_bench(build_tree, root, descendants);
		if (warm.status < 0) {
			summary.status = warm.status;
			return summary;
		}
	}

	for (unsigned sample = 0; sample < BENCH_SAMPLES; ++sample) {
		bench_result_t result;

		s3k_sleep_until(0);
		result = run_bench(build_tree, root, descendants);
		if (result.status < 0) {
			summary.status = result.status;
			return summary;
		}

		cycle_stats_update(&summary.derive, result.derive_cycles);
		cycle_stats_update(&summary.revoke, result.revoke_cycles);
		call_stats_update(&summary.revoke_calls, result.revoke_calls);
	}

	return summary;
}

static void print_summary_row(const char *profile, unsigned descendants, bench_summary_t summary)
{
	printf("%-5s descendants=%2u | derive cycles min/avg/max = %6" PRIu64 "/%6" PRIu64 "/%6" PRIu64
	       " | revoke cycles min/avg/max = %6" PRIu64 "/%6" PRIu64 "/%6" PRIu64
	       " | revoke calls min/avg/max = %2u/%2u/%2u\n",
	       profile, descendants, summary.derive.min, cycle_stats_avg(&summary.derive), summary.derive.max,
	       summary.revoke.min, cycle_stats_avg(&summary.revoke), summary.revoke.max, summary.revoke_calls.min,
	       call_stats_avg(&summary.revoke_calls), summary.revoke_calls.max);
}

static void print_config(const s3k_cap_mem_t *ram_cap, unsigned max_descendants)
{
	printf("=== uclb memory revocation benchmark ===\n");
	printf("pid                      : %u\n", (unsigned)s3k_pid_get());
	printf("root_cap_index           : %u\n", ROOT_RAM_CAP);
	printf("root_cap_begin           : 0x%08" PRIx32 "\n", ram_cap->begin);
	printf("root_cap_size            : 0x%08" PRIx32 "\n", ram_cap->end);
	printf("root_cap_initial_cfree   : %u\n", ram_cap->cfree);
	printf("root_cap_csize           : %u\n", ram_cap->csize);
	printf("tested_descendants       : 1..%u\n", max_descendants);
	printf("test_region_base         : 0x%08x\n", BENCH_BASE);
	printf("test_region_size         : 0x%08x\n", BENCH_REGION_SIZE);
	printf("test_region_stride       : 0x%08x\n", BENCH_STRIDE);
	printf("warmup_runs_per_size     : %u\n", BENCH_WARMUP);
	printf("measured_runs_per_size   : %u\n", BENCH_SAMPLES);
	printf("\n");
	printf("=== output format ===\n");
	printf("profile | descendants | derive cycles min/avg/max | revoke cycles min/avg/max | revoke call count min/avg/max\n");
	printf("\n");
}

static int benchmark_profile(const char *profile, build_tree_fn_t build_tree, s3k_index_t root, unsigned max_descendants)
{
	printf("=== profile: %s ===\n", profile);
	for (unsigned descendants = 1; descendants <= max_descendants; ++descendants) {
		bench_summary_t summary = benchmark_one_size(build_tree, root, descendants);

		if (summary.status < 0) {
			printf("%-5s descendants=%2u | error = %d (%s)\n", profile, descendants, summary.status,
			       err_name(summary.status));
			return summary.status;
		}

		print_summary_row(profile, descendants, summary);
	}
	printf("\n");

	return S3K_SUCCESS;
}

int main(void)
{
	s3k_cap_mem_t ram_cap;
	unsigned max_descendants;
	int err;

	s3k_sync();

	err = s3k_mem_get(ROOT_RAM_CAP, &ram_cap);
	if (err < 0) {
		printf("failed to read root RAM capability: %d (%s)\n", err, err_name(err));
		return 1;
	}

	max_descendants = (ram_cap.csize > 0) ? (unsigned)(ram_cap.csize - 1) : 0;
	if (BENCH_MAX_DESCENDANTS != 0U && max_descendants > BENCH_MAX_DESCENDANTS) {
		max_descendants = BENCH_MAX_DESCENDANTS;
	}

	print_config(&ram_cap, max_descendants);

	err = benchmark_profile("flat", build_flat_tree, ROOT_RAM_CAP, max_descendants);
	if (err < 0) {
		printf("benchmark aborted during flat profile: %d (%s)\n", err, err_name(err));
		return 1;
	}

	err = benchmark_profile("chain", build_chain_tree, ROOT_RAM_CAP, max_descendants);
	if (err < 0) {
		printf("benchmark aborted during chain profile: %d (%s)\n", err, err_name(err));
		return 1;
	}

	printf("benchmark_complete\n");
	return 0;
}
