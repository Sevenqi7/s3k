#pragma once

#include "s3k/types.h"

typedef struct s3k_uclb_cfr {
	s3k_word_t base;
	s3k_word_t limit;
	s3k_word_t meta;
} s3k_uclb_cfr_t;

static inline int s3k_uclb_get(s3k_index_t index)
{
	register s3k_word_t a0 __asm__("a0") = index;
	register s3k_word_t a1 __asm__("a1");
	__asm__ volatile(".word 0x0005558b" : "=r"(a1) : "r"(a0) : "memory");
	return (int)a1;
}

static inline int s3k_uclb_revoke(s3k_index_t index)
{
	register s3k_word_t a0 __asm__("a0") = index;
	register s3k_word_t a1 __asm__("a1");
	__asm__ volatile(".word 0x0005458b" : "=r"(a1) : "r"(a0) : "memory");
	return (int)a1;
}

static inline int s3k_uclb_delete(s3k_index_t index)
{
	register s3k_word_t a0 __asm__("a0") = index;
	register s3k_word_t a1 __asm__("a1");
	__asm__ volatile(".word 0x0005658b" : "=r"(a1) : "r"(a0) : "memory");
	return (int)a1;
}

static inline s3k_word_t s3k_uclb_cfr_base(void)
{
	s3k_word_t val;
	__asm__ volatile("csrr %0, 0xCC0" : "=r"(val));
	return val;
}

static inline s3k_word_t s3k_uclb_cfr_limit(void)
{
	s3k_word_t val;
	__asm__ volatile("csrr %0, 0xCC1" : "=r"(val));
	return val;
}

static inline s3k_word_t s3k_uclb_cfr_meta(void)
{
	s3k_word_t val;
	__asm__ volatile("csrr %0, 0xCC2" : "=r"(val));
	return val;
}

static inline s3k_uclb_cfr_t s3k_uclb_cfr_read(void)
{
	return (s3k_uclb_cfr_t){
		.base = s3k_uclb_cfr_base(),
		.limit = s3k_uclb_cfr_limit(),
		.meta = s3k_uclb_cfr_meta(),
	};
}

static inline s3k_index_t s3k_uclb_meta_index(s3k_word_t meta)
{
	return (s3k_index_t)((meta >> 21) & 0x7ff);
}

static inline s3k_fuel_t s3k_uclb_meta_cfree(s3k_word_t meta)
{
	return (s3k_fuel_t)((meta >> 12) & 0x1ff);
}

static inline s3k_fuel_t s3k_uclb_meta_csize(s3k_word_t meta)
{
	return (s3k_fuel_t)((meta >> 3) & 0x1ff);
}

static inline s3k_mem_perm_t s3k_uclb_meta_perm(s3k_word_t meta)
{
	return (s3k_mem_perm_t)(meta & 0x7);
}
