if (get_option('platform') == 'qemu_virt')
	app1_platform_uart = files('../../../revoke_test/app1/platform/ns16550a.c')
	app1_platform_ld = meson.current_source_dir() / '../../../revoke_test/app1/platform/qemu_virt.ld'
elif (get_option('platform') == 'cheshire') or (get_option('platform') == 'cheshire2')
	app1_platform_uart = files('../../../revoke_test/app1/platform/ti16750.c')
	app1_platform_ld = meson.current_source_dir() / '../../../revoke_test/app1/platform/cheshire.ld'
else
	error('Unknown platform: ' + get_option('platform'))
endif
