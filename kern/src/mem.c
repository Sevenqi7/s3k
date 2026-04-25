#include "mem.h"

#include "csr.h"
#include "macro.h"
#include "pmp.h"
#include "preempt.h"
#include "proc.h"

/**
 * Table of memory capabilities.
 */
static mem_t mem_table[MEM_TABLE_SIZE];
static bool clb_enabled;
static clb_line_t next_clb_line;

static void _invalidate_clb_cap(index_t index);
static int _fill_clb_cap(index_t index);

/**
 * Initialize the memory capabilities.
 */
void mem_init(mem_t init_mems[])
{
	for (index_t i = 0; i < NUM_MEMORY_CAPS; ++i) {
		mem_table[i * MAX_MEMORY_FUEL] = (mem_t){
			.owner = 1,
			.base = init_mems[i].base,
			.size = init_mems[i].size,
			.rwx = init_mems[i].rwx,
			.cfree = MAX_MEMORY_FUEL,
			.csize = MAX_MEMORY_FUEL,
		};
	}

	csrw_mctable_base((word_t)mem_table);
	next_clb_line = 0;
	mem_clb_set_enabled(false);
}

void mem_clb_set_enabled(bool enabled)
{
	/*
	 * Flush while disabled so stale cache lines never survive a switch
	 * between legacy PMP mode and CLB mode.
	 */
	csrw_mclb_ctl(0);
	mclb_flush();
	csrw_mclb_ctl(enabled ? 1 : 0);
	clb_enabled = enabled;
}

bool mem_clb_enabled(void)
{
	return clb_enabled;
}

/**
 * Check if a memory access is valid.
 */
bool mem_valid_access(pid_t owner, index_t i)
{
	return (i < ARRAY_SIZE(mem_table)) && (mem_table[i].owner == owner);
}

/**
 * Check if the read-write-execute permissions are valid.
 */
static bool _valid_rwx(word_t rwx)
{
	return ((rwx & MEM_PERM_R) == MEM_PERM_R) || (rwx == MEM_PERM_NONE);
}

/**
 * Check if a memory capability can be derived.
 */
static bool _derivable(mem_t parent, fuel_t csize, word_t rwx, word_t base, word_t size)
{
	return (base + size > base) && (parent.cfree > csize) && (parent.base <= base)
	       && (base + size <= parent.base + parent.size) && ((parent.rwx & rwx) == rwx) && (csize > 0)
	       && _valid_rwx(rwx);
}

/**
 * Check if the PMP arguments are valid.
 */
static bool _valid_pmp_args(mem_t cap, word_t slot, word_t rwx, word_t addr)
{
	word_t base = pmp_napot_decode_base(addr);
	word_t size = pmp_napot_decode_size(addr);

	return (slot > 0) && (slot <= MAX_PMP_SLOT) && (cap.base <= base) && (base + size <= cap.base + cap.size)
	       && ((rwx & cap.rwx) == rwx) && _valid_rwx(rwx);
}

/**
 * Transfer a memory capability to a new owner.
 */
int mem_transfer(pid_t owner, index_t i, pid_t new_owner)
{
	if (UNLIKELY(!mem_valid_access(owner, i))) {
		return ERR_INVALID_ACCESS;
	}

	// If PMP config is set, clear it.
	if (mem_table[i].slot != 0) {
		proc_pmp_clear(owner, mem_table[i].slot - 1);
		mem_table[i].slot = 0; // Clear the PMP slot.
	}

	// Set the new owner.
	mem_table[i].owner = new_owner;

	return ERR_SUCCESS;
}

int mem_introspect(pid_t owner, index_t i, fuel_t offset, mem_t *cap)
{
	if (UNLIKELY(!mem_valid_access(owner, i))) {
		return ERR_INVALID_ACCESS;
	}

	if (offset >= mem_table[i].csize) {
		return ERR_INVALID_ARGUMENT;
	}

	*cap = mem_table[i + offset];
	return ERR_SUCCESS;
}

/**
 * Derive a memory capability.
 */
int mem_derive(pid_t owner, index_t i, pid_t target, fuel_t cfree, mem_perm_t rwx, mem_addr_t base, mem_addr_t size)
{
	if (UNLIKELY(!mem_valid_access(owner, i))) {
		return ERR_INVALID_ACCESS;
	}

	// Check if the memory capability can be derived.
	if (UNLIKELY(!_derivable(mem_table[i], cfree, rwx, base, size))) {
		return ERR_INVALID_ARGUMENT;
	}

	// Update the current memory capability.
	mem_table[i].cfree -= cfree;

	// Calculate the index of the new memory capability.
	word_t j = i + mem_table[i].cfree;

	// Create the new memory capability.
	mem_table[j] = (mem_t){
		.owner = target,
		.cfree = cfree,
		.csize = cfree,
		.slot = 0,
		.rwx = rwx,
		.base = base,
		.size = size,
	};

	if (clb_enabled) {
		/*
		 * Keep cached parent metadata coherent for uclb.get/revoke users.
		 * Only prefill the child when it is expected to be consumed by the
		 * currently running process.
		 */
		_invalidate_clb_cap(i);
		if (target == owner) {
			_fill_clb_cap(j);
		}
	}

	// Return the index of the new memory capability.
	return j;
}

/**
 * Revokes a memory capability and its children.
 */
int mem_revoke(pid_t owner, index_t i)
{
	if (UNLIKELY(!mem_valid_access(owner, i))) {
		return ERR_INVALID_ACCESS;
	}

	// Revoke the child capabilities.
	while (mem_table[i].cfree < mem_table[i].csize) {
		// Get the next child capability index.
		index_t j = i + mem_table[i].cfree;

		// Clear the PMP slot if it is set.
		if (mem_table[j].slot != 0) {
			proc_pmp_clear(mem_table[j].owner, mem_table[j].slot - 1);
		}
		// Invalidate the child capability.
		mem_table[j].owner = INVALID_PID;
		if (clb_enabled) {
			_invalidate_clb_cap(j);
		}

		// Reclaim the child's capability table.
		mem_table[i].cfree += mem_table[j].cfree;

		if (UNLIKELY(preempt()))
			break;
	}

	if (clb_enabled) {
		_invalidate_clb_cap(i);
	}

	// Return the number of unrevoked capabilities.
	return mem_table[i].csize - mem_table[i].cfree;
}

/**
 * Deletes a memory capability by invalidating its process ID.
 */
int mem_delete(pid_t owner, index_t i)
{
	if (UNLIKELY(!mem_valid_access(owner, i))) {
		return ERR_INVALID_ACCESS;
	}

	// Clear the PMP slot if it is set.
	if (mem_table[i].slot != 0) {
		proc_pmp_clear(owner, mem_table[i].slot - 1);
		mem_table[i].slot = 0;
	}

	// Invalidate the capability.
	mem_table[i].owner = INVALID_PID;
	if (clb_enabled) {
		_invalidate_clb_cap(i);
	}

	return ERR_SUCCESS;
}

/**
 * Enables a memory capability by setting the PMP slot.
 */
int mem_pmp_set(pid_t owner, index_t i, pmp_slot_t slot, word_t rwx, word_t addr)
{
	if (UNLIKELY(!mem_valid_access(owner, i))) {
		return ERR_INVALID_ACCESS;
	}

	// Validate PMP arguments.
	if (UNLIKELY(!_valid_pmp_args(mem_table[i], slot, rwx, addr))) {
		return ERR_INVALID_ARGUMENT;
	}

	// Check if the slot is already in use.
	if (UNLIKELY(proc_pmp_is_set(owner, slot - 1))) {
		return ERR_SLOT_IN_USE;
	}

	// Clear the existing PMP slot if set.
	if (mem_table[i].slot != 0) {
		proc_pmp_clear(owner, mem_table[i].slot - 1);
	}

	// Set the new PMP slot and update the memory table.
	proc_pmp_set(owner, slot - 1, rwx, addr);
	mem_table[i].slot = slot;

	return ERR_SUCCESS;
}

/**
 * Retrieves the PMP configuration for a memory capability.
 */
int mem_pmp_get(pid_t owner, index_t i, pmp_slot_t *slot, mem_perm_t *rwx, pmp_addr_t *addr)
{
	if (UNLIKELY(!mem_valid_access(owner, i))) {
		return ERR_INVALID_ACCESS;
	}

	// If no PMP slot is set.
	if (mem_table[i].slot == 0) {
		*slot = 0;
		*rwx = 0;
		*addr = 0;
		return ERR_SUCCESS;
	}

	// Retrieve the PMP configuration.
	*slot = mem_table[i].slot;
	proc_pmp_get(owner, mem_table[i].slot - 1, rwx, addr);

	return ERR_SUCCESS;
}

/**
 * Disables a memory capability by clearing the PMP slot.
 */
int mem_pmp_clear(pid_t owner, index_t i)
{
	if (UNLIKELY(!mem_valid_access(owner, i))) {
		return ERR_INVALID_ACCESS;
	}

	// Clear the PMP slot if it is set.
	if (mem_table[i].slot != 0) {
		proc_pmp_clear(owner, mem_table[i].slot - 1);
		mem_table[i].slot = 0;
	}

	return ERR_SUCCESS;
}

static inline uint32_t _pack_clb_meta(index_t i, fuel_t cfree, fuel_t csize, mem_perm_t rwx)
{
	return ((uint32_t)(i & 0x7ff) << 21) | ((uint32_t)(cfree & 0x1ff) << 12) | ((uint32_t)(csize & 0x1ff) << 3)
	       | (uint32_t)(rwx & MEM_PERM_RWX);
}

static inline bool _cap_contains_addr(mem_t cap, word_t addr)
{
	return (cap.size != 0) && (cap.base + cap.size > cap.base) && (cap.base <= addr) && (addr < cap.base + cap.size);
}

static inline uint32_t _pack_clb_meta(index_t i, fuel_t cfree, fuel_t csize, mem_perm_t rwx);

static inline index_t _clb_meta_index(word_t meta)
{
	return (index_t)((meta >> 21) & 0x7ff);
}

static int _find_cached_clb_line(index_t index)
{
	for (clb_line_t line = 0; line < MAX_CLB_LINE; ++line) {
		if (mclb_read(line) != ERR_SUCCESS) {
			continue;
		}
		if (_clb_meta_index(csrr_uclb_cfr_meta()) == index) {
			return (int)line;
		}
	}

	return -1;
}

static int _find_free_clb_line(void)
{
	for (clb_line_t line = 0; line < MAX_CLB_LINE; ++line) {
		if (mclb_read(line) != ERR_SUCCESS) {
			return (int)line;
		}
	}

	return -1;
}

static void _invalidate_clb_cap(index_t index)
{
	for (clb_line_t line = 0; line < MAX_CLB_LINE; ++line) {
		if (mclb_read(line) != ERR_SUCCESS) {
			continue;
		}
		if (_clb_meta_index(csrr_uclb_cfr_meta()) == index) {
			mclb_invalid(line);
		}
	}
}

static int _fill_clb_cap(index_t index)
{
	word_t limit = mem_table[index].base + mem_table[index].size;
	int line = _find_cached_clb_line(index);
	if (line < 0) {
		line = _find_free_clb_line();
	}
	if (line < 0) {
		line = next_clb_line;
		next_clb_line = (clb_line_t)((next_clb_line + 1) % MAX_CLB_LINE);
		mclb_invalid((clb_line_t)line);
	}

	csrw_mclb_setup_base(mem_table[index].base);
	csrw_mclb_setup_limit(limit);
	csrw_mclb_setup_meta(_pack_clb_meta(index, mem_table[index].cfree, mem_table[index].csize, mem_table[index].rwx));
	mclb_fill((clb_line_t)line);
	return ERR_SUCCESS;
}

int mem_clb_fill(pid_t owner, word_t addr)
{
	for (index_t i = 0; i < ARRAY_SIZE(mem_table); ++i) {
		if (UNLIKELY(!mem_valid_access(owner, i) || !_cap_contains_addr(mem_table[i], addr))) {
			continue;
		}

		return _fill_clb_cap(i);
	}

	return ERR_INVALID_ACCESS;
}
