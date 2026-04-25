#include "exception.h"

#include "current.h"
#include "mem.h"

enum exception_cause {
	INSTRUCTION_ADDRESS_MISALIGNED = 0,
	INSTRUCTION_ACCESS_FAULT = 1,
	ILLEGAL_INSTRUCTION = 2,
	BREAKPOINT = 3,
	LOAD_ADDRESS_MISALIGNED = 4,
	LOAD_ACCESS_FAULT = 5,
	STORE_AMO_ADDRESS_MISALIGNED = 6,
	STORE_AMO_ACCESS_FAULT = 7,
	ECALL_U = 8,
	ECALL_S = 9,
	ECALL_M = 11,
	INSTRUCTION_PAGE_FAULT = 12,
	LOAD_PAGE_FAULT = 13,
	STORE_AMO_PAGE_FAULT = 15,
	CLB_MISS = 24,
};

/* mret instruction encoding */
#define MRET 0x30200073

/**
 * Handle an mret instruction.
 */
proc_t *_handle_mret(void)
{
	current->regs.pc = current->trap.epc;
	current->regs.sp = current->trap.esp;
	current->trap.ecause = 0;
	current->trap.eval = 0;
	current->trap.epc = 0;
	current->trap.esp = 0;
	return current;
}

/**
 * Delegates an exception to the current process.
 */
proc_t *_handle_delegate(word_t cause, word_t tval)
{
	// Records the exception information
	current->trap.ecause = cause;
	current->trap.eval = tval;
	current->trap.epc = current->regs.pc;
	current->trap.esp = current->regs.sp;
	// Sets the PC and SP to the trap handler
	current->regs.pc = current->trap.tpc;
	current->regs.sp = current->trap.tsp;
	return current;
}

static proc_t *_handle_clb_miss(word_t tval)
{
	if (mem_clb_fill(current->pid, tval) == ERR_SUCCESS) {
		return current;
	}

	return _handle_delegate(CLB_MISS, tval);
}

proc_t *exception_handler(word_t cause, word_t tval)
{
	// If mret instruction
	if (cause == ILLEGAL_INSTRUCTION && tval == MRET) {
		return _handle_mret();
	}
	if (cause == CLB_MISS) {
		return _handle_clb_miss(tval);
	}
	// If not mret instruction
	return _handle_delegate(cause, tval);
}
