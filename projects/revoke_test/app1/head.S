.globl _start

.section .text.init

_start:
	.option push
	.option norelax
	la	gp,__global_pointer$
	.option pop
	la	sp,__stack_top

	call	main
_hang:
	j	_hang
