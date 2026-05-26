#include "s3k.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define ROOT_RAM_CAP 0U
#define GET_BENCH_ITERS 2000U
#define DELETE_BENCH_COUNT 6U
#define DELETE_BENCH_SAMPLES 16U
#define WORKSPACE_PARENT_FUEL 15U
#define CAP_REGION_SIZE 0x1000U
#define CAP_REGION_BASE 0x80020000U
#define WORKSPACE_SIZE 0x080000U
#define GET_TARGET_BASE CAP_REGION_BASE
#define SYS_DELETE_BASE (CAP_REGION_BASE + 0x010000U)
#define UCLB_DELETE_BASE (CAP_REGION_BASE + 0x020000U)

static volatile uint64_t sink;

static inline uint64_t read_cycle(void)
{
	uint64_t value;
	__asm__ volatile("csrr %0, cycle" : "=r"(value));
	return value;
}

static bool check_status(const char *label, int status)
{
	if (status == S3K_SUCCESS) {
		return true;
	}

	printf("%s failed: %d\n", label, status);
	return false;
}

static s3k_index_t derive_cap_ex(s3k_index_t parent, s3k_fuel_t cfree,
				 s3k_mem_perm_t perm, s3k_mem_addr_t base,
				 s3k_mem_addr_t size)
{
	int status = s3k_mem_derive(parent, cfree, perm, base, size);
	if (status < 0) {
		printf("derive(parent=%u, cfree=%u, perm=%u, base=0x%08" PRIx32
		       ", size=0x%08" PRIx32 ") failed: %d\n",
		       parent, cfree, perm, base, size, status);
		return UINT32_MAX;
	}

	return (s3k_index_t)status;
}

static s3k_index_t derive_cap(s3k_index_t parent, s3k_mem_perm_t perm,
			      s3k_mem_addr_t base)
{
	return derive_cap_ex(parent, 1, perm, base, CAP_REGION_SIZE);
}

static bool revoke_cap_until_done(const char *label, s3k_index_t index)
{
	for (;;) {
		int status = s3k_mem_revoke(index);
		if (status < 0) {
			printf("%s revoke failed: %d\n", label, status);
			return false;
		}
		if (status == 0) {
			return true;
		}
	}
}

static void warm_cap_line(s3k_mem_addr_t base)
{
	volatile uint32_t *word = (volatile uint32_t *)(uintptr_t)base;
	sink += *word;
}

static bool derive_delete_caps(s3k_index_t parent, s3k_mem_addr_t base,
			       s3k_index_t *indices, unsigned count)
{
	for (unsigned i = 0; i < count; ++i) {
		indices[i] = derive_cap(parent, S3K_MEM_PERM_R,
					base + i * CAP_REGION_SIZE);
		if (indices[i] == UINT32_MAX) {
			return false;
		}
	}

	return true;
}

static uint64_t bench_mem_get(s3k_index_t index, unsigned iters)
{
	s3k_cap_mem_t cap;
	uint64_t local = 0;
	uint64_t start = read_cycle();

	for (unsigned i = 0; i < iters; ++i) {
		int status = s3k_mem_get(index, &cap);
		if (status != S3K_SUCCESS) {
			printf("mem_get iteration %u failed: %d\n", i, status);
			return UINT64_MAX;
		}

		local += cap.begin;
		local += cap.end;
		local += cap.cfree;
		local += cap.csize;
		local += cap.rwx;
	}

	sink += local;
	return read_cycle() - start;
}

static uint64_t bench_uclb_get(s3k_index_t index, unsigned iters)
{
	uint64_t local = 0;
	uint64_t start = read_cycle();

	for (unsigned i = 0; i < iters; ++i) {
		int status = s3k_uclb_get(index);
		if (status != S3K_SUCCESS) {
			printf("uclb.get iteration %u failed: %d\n", i, status);
			return UINT64_MAX;
		}

		s3k_uclb_cfr_t cfr = s3k_uclb_cfr_read();
		local += cfr.base;
		local += cfr.limit;
		local += cfr.meta;
	}

	sink += local;
	return read_cycle() - start;
}

static uint64_t bench_delete_batches(s3k_index_t parent,
				     s3k_mem_addr_t delete_base,
				     unsigned samples, bool use_uclb)
{
	s3k_index_t delete_indices[DELETE_BENCH_COUNT];
	uint64_t local = 0;
	uint64_t total = 0;
	const char *label = use_uclb ? "uclb_delete" : "mem_delete";

	for (unsigned sample = 0; sample < samples; ++sample) {
		uint64_t start;

		if (!derive_delete_caps(parent, delete_base, delete_indices,
					DELETE_BENCH_COUNT)) {
			return UINT64_MAX;
		}

		start = read_cycle();
		for (unsigned i = 0; i < DELETE_BENCH_COUNT; ++i) {
			int status = use_uclb ?
				s3k_uclb_delete(delete_indices[i]) :
				s3k_mem_delete(delete_indices[i]);
			if (status != S3K_SUCCESS) {
				printf("%s sample %u iteration %u failed: %d\n",
				       label, sample, i, status);
				return UINT64_MAX;
			}

			if (use_uclb) {
				s3k_uclb_cfr_t cfr = s3k_uclb_cfr_read();
				local += cfr.base;
				local += cfr.limit;
				local += cfr.meta;
			}
		}
		total += read_cycle() - start;

		if (!revoke_cap_until_done(label, parent)) {
			return UINT64_MAX;
		}
	}

	sink += local;
	return total;
}

int main(void)
{
	s3k_index_t workspace_parent;
	s3k_index_t get_index;
	uint64_t mem_get_cycles;
	uint64_t uclb_get_cycles;
	uint64_t mem_delete_cycles;
	uint64_t uclb_delete_cycles;
	uint64_t delete_ops = (uint64_t)DELETE_BENCH_SAMPLES * DELETE_BENCH_COUNT;

	s3k_sync();

	printf("=== mem_perf_compare ===\n");
	printf("pid=%u\n", (unsigned)s3k_pid_get());
	printf("workspace_fuel=%u delete_samples=%u\n",
	       WORKSPACE_PARENT_FUEL, DELETE_BENCH_SAMPLES);

	workspace_parent = derive_cap_ex(ROOT_RAM_CAP, WORKSPACE_PARENT_FUEL,
					 S3K_MEM_PERM_RW, CAP_REGION_BASE,
					 WORKSPACE_SIZE);
	if (workspace_parent == UINT32_MAX) {
		return 1;
	}

	get_index = derive_cap(workspace_parent, S3K_MEM_PERM_R, GET_TARGET_BASE);
	if (get_index == UINT32_MAX) {
		return 1;
	}
	warm_cap_line(GET_TARGET_BASE);

	if (!check_status("warmup mem_get", s3k_mem_get(get_index, &(s3k_cap_mem_t){0}))) {
		return 1;
	}

	if (!check_status("warmup uclb.get", s3k_uclb_get(get_index))) {
		return 1;
	}

	mem_get_cycles = bench_mem_get(get_index, GET_BENCH_ITERS);
	uclb_get_cycles = bench_uclb_get(get_index, GET_BENCH_ITERS);
	if (!revoke_cap_until_done("get_phase", workspace_parent)) {
		return 1;
	}

	mem_delete_cycles =
		bench_delete_batches(workspace_parent, SYS_DELETE_BASE,
				     DELETE_BENCH_SAMPLES, false);
	uclb_delete_cycles =
		bench_delete_batches(workspace_parent, UCLB_DELETE_BASE,
				     DELETE_BENCH_SAMPLES, true);

	if (mem_get_cycles == UINT64_MAX || uclb_get_cycles == UINT64_MAX ||
	    mem_delete_cycles == UINT64_MAX || uclb_delete_cycles == UINT64_MAX) {
		return 1;
	}

	printf("mem_get total=%" PRIu64 " avg=%" PRIu64 "\n",
	       mem_get_cycles, mem_get_cycles / GET_BENCH_ITERS);
	printf("uclb_get total=%" PRIu64 " avg=%" PRIu64 "\n",
	       uclb_get_cycles, uclb_get_cycles / GET_BENCH_ITERS);
	printf("mem_delete total=%" PRIu64 " avg=%" PRIu64 "\n",
	       mem_delete_cycles, mem_delete_cycles / delete_ops);
	printf("uclb_delete total=%" PRIu64 " avg=%" PRIu64 "\n",
	       uclb_delete_cycles, uclb_delete_cycles / delete_ops);
	printf("sink=%" PRIu64 "\n", sink);
	printf("mem_perf_compare_complete\n");
	return 0;
}
