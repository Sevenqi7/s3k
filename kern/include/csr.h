#pragma once

#include "types.h"

#if __riscv_xlen == 32
#define SATP_PID_SHIFT 22
#elif __riscv_xlen == 64
#define SATP_PID_SHIFT 44
#else
#error "Unsupported RISC-V architecture. Only 32-bit and 64-bit are supported."
#endif

static inline uint64_t csrr_mcycle(void)
{
	uint64_t val;
	__asm__ volatile("csrr %0, mcycle" : "=r"(val));
	return val;
}

static inline void csrw_mcycle(uint64_t val)
{
	__asm__ volatile("csrw mcycle,%0" ::"r"(val));
}

static inline word_t csrr_mip(void)
{
	word_t val;
	__asm__ volatile("csrr %0, mip" : "=r"(val));
	return val;
}

static inline word_t csrr_mhartid(void)
{
	word_t val;
	__asm__ volatile("csrr %0, mhartid" : "=r"(val));
	return val;
}

static inline void csrw_satp_pid(pid_t pid)
{
	word_t val = ((word_t)pid) << SATP_PID_SHIFT;
	__asm__ volatile("csrw satp,%0" ::"r"(val));
}

static inline void csrw_mclb_ctl(word_t val)
{
	__asm__ volatile("csrw 0x7C0,%0" ::"r"(val));
}

static inline void csrw_mctable_base(word_t val)
{
	__asm__ volatile("csrw 0x7C1,%0" ::"r"(val));
}

static inline void csrw_mclb_setup_base(word_t val)
{
	__asm__ volatile("csrw 0x7C2,%0" ::"r"(val));
}

static inline void csrw_mclb_setup_limit(word_t val)
{
	__asm__ volatile("csrw 0x7C3,%0" ::"r"(val));
}

static inline void csrw_mclb_setup_meta(uint32_t val)
{
	__asm__ volatile("csrw 0x7C4,%0" ::"r"((word_t)val));
}

static inline void mclb_fill(clb_line_t line)
{
	register word_t a0 __asm__("a0") = line;
	__asm__ volatile(".word 0x0005000b" : : "r"(a0) : "memory");
}

static inline void mclb_flush(void)
{
	__asm__ volatile(".word 0x0000100b" ::: "memory");
}

static inline int mclb_read(clb_line_t line)
{
	register word_t a0 __asm__("a0") = line;
	register word_t a1 __asm__("a1");
	__asm__ volatile(".word 0x0005258b" : "=r"(a1) : "r"(a0) : "memory");
	return (int)a1;
}

static inline void mclb_invalid(clb_line_t line)
{
	register word_t a0 __asm__("a0") = line;
	__asm__ volatile(".word 0x0005300b" : : "r"(a0) : "memory");
}

static inline word_t csrr_uclb_cfr_base(void)
{
	word_t val;
	__asm__ volatile("csrr %0, 0xCC0" : "=r"(val));
	return val;
}

static inline word_t csrr_uclb_cfr_limit(void)
{
	word_t val;
	__asm__ volatile("csrr %0, 0xCC1" : "=r"(val));
	return val;
}

static inline word_t csrr_uclb_cfr_meta(void)
{
	word_t val;
	__asm__ volatile("csrr %0, 0xCC2" : "=r"(val));
	return val;
}
