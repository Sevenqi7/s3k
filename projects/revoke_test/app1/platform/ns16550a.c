#include <stdio.h>

extern volatile int __uart_base[];

#define LSR_RX_READY 0x1
#define LSR_TX_READY 0x60

struct uart_regs {
	union {
		char rbr;
		char thr;
	};

	char ier;

	union {
		char iir;
		char fcr;
	};

	char lcr;
	char __padding;
	char lsr;
};

int __uart_putc(char c, FILE *f)
{
	(void)f;
	volatile struct uart_regs *regs = (struct uart_regs *)__uart_base;
	while (!(regs->lsr & LSR_TX_READY)) {
	}
	regs->thr = (unsigned char)c;
	return (unsigned char)c;
}

int __uart_getc(FILE *f)
{
	(void)f;
	return 0;
}

static FILE __stdio = FDEV_SETUP_STREAM(__uart_putc, __uart_getc, NULL, _FDEV_SETUP_RW);

FILE *const stdin = &__stdio;
__strong_reference(stdin, stdout);
__strong_reference(stdin, stderr);
