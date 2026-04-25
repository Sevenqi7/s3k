subdir('platform')

uclb_revoke_test_elf = executable(
	'uclb_revoke_test.elf',
	sources: files(
		'../../revoke_test/app1/head.S',
		'main.c',
	) + app1_platform_uart,
	c_args: [
		'-specs=picolibc.specs',
		'-DUART_REG_STRIDE=' + get_option('uart_stride').to_string(),
	],
	link_args: [
		'-nostartfiles',
		'-specs=picolibc.specs',
		'-T', app1_platform_ld,
	],
	dependencies: [
		libs3k_dep,
	],
)
