#include "s3k.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define ROOT_RAM_CAP 0U
#define GET_BENCH_ITERS 2000U
#define DELETE_BENCH_COUNT 6U
#define CAP_REGION_SIZE 0x1000U
#define CAP_REGION_BASE 0x80020000U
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

static s3k_index_t derive_cap(s3k_index_t parent, s3k_mem_addr_t base)
{
	int status = s3k_mem_derive(parent, 1, S3K_MEM_PERM_R, base, CAP_REGION_SIZE);
	if (status < 0) {
		printf("derive(base=0x%08" PRIx32 ") failed: %d\n", base, status);
		return UINT32_MAX;
	}

	return (s3k_index_t)status;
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

static uint64_t bench_mem_delete(const s3k_index_t *indices, unsigned count)
{
	uint64_t start = read_cycle();

	for (unsigned i = 0; i < count; ++i) {
		int status = s3k_mem_delete(indices[i]);
		if (status != S3K_SUCCESS) {
			printf("mem_delete iteration %u failed: %d\n", i, status);
			return UINT64_MAX;
		}
	}

	return read_cycle() - start;
}

static uint64_t bench_uclb_delete(const s3k_index_t *indices, unsigned count)
{
	uint64_t local = 0;
	uint64_t start = read_cycle();

	for (unsigned i = 0; i < count; ++i) {
		int status = s3k_uclb_delete(indices[i]);
		if (status != S3K_SUCCESS) {
			printf("uclb.delete iteration %u failed: %d\n", i, status);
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

int main(void)
{
	s3k_index_t get_index;
	s3k_index_t sys_delete_indices[DELETE_BENCH_COUNT];
	s3k_index_t uclb_delete_indices[DELETE_BENCH_COUNT];
	uint64_t mem_get_cycles;
	uint64_t uclb_get_cycles;
	uint64_t mem_delete_cycles;
	uint64_t uclb_delete_cycles;

	s3k_sync();

	printf("=== mem_perf_compare ===\n");
	printf("pid=%u\n", (unsigned)s3k_pid_get());

	get_index = derive_cap(ROOT_RAM_CAP, CAP_REGION_BASE);
	if (get_index == UINT32_MAX) {
		return 1;
	}

	for (unsigned i = 0; i < DELETE_BENCH_COUNT; ++i) {
		sys_delete_indices[i] = derive_cap(ROOT_RAM_CAP, SYS_DELETE_BASE + i * CAP_REGION_SIZE);
		if (sys_delete_indices[i] == UINT32_MAX) {
			return 1;
		}
	}

	for (unsigned i = 0; i < DELETE_BENCH_COUNT; ++i) {
		uclb_delete_indices[i] = derive_cap(ROOT_RAM_CAP, UCLB_DELETE_BASE + i * CAP_REGION_SIZE);
		if (uclb_delete_indices[i] == UINT32_MAX) {
			return 1;
		}
	}

	if (!check_status("warmup mem_get", s3k_mem_get(get_index, &(s3k_cap_mem_t){0}))) {
		return 1;
	}

	if (!check_status("warmup uclb.get", s3k_uclb_get(get_index))) {
		return 1;
	}

	mem_get_cycles = bench_mem_get(get_index, GET_BENCH_ITERS);
	uclb_get_cycles = bench_uclb_get(get_index, GET_BENCH_ITERS);
	mem_delete_cycles = bench_mem_delete(sys_delete_indices, DELETE_BENCH_COUNT);
	uclb_delete_cycles = bench_uclb_delete(uclb_delete_indices, DELETE_BENCH_COUNT);

	if (mem_get_cycles == UINT64_MAX || uclb_get_cycles == UINT64_MAX ||
	    mem_delete_cycles == UINT64_MAX || uclb_delete_cycles == UINT64_MAX) {
		return 1;
	}

	printf("mem_get total=%" PRIu64 " avg=%" PRIu64 "\n",
	       mem_get_cycles, mem_get_cycles / GET_BENCH_ITERS);
	printf("uclb_get total=%" PRIu64 " avg=%" PRIu64 "\n",
	       uclb_get_cycles, uclb_get_cycles / GET_BENCH_ITERS);
	printf("mem_delete total=%" PRIu64 " avg=%" PRIu64 "\n",
	       mem_delete_cycles, mem_delete_cycles / DELETE_BENCH_COUNT);
	printf("uclb_delete total=%" PRIu64 " avg=%" PRIu64 "\n",
	       uclb_delete_cycles, uclb_delete_cycles / DELETE_BENCH_COUNT);
	printf("sink=%" PRIu64 "\n", sink);
	printf("mem_perf_compare_complete\n");
	return 0;
}
