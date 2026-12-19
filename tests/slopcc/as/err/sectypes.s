# Section names GNU as gives a type or flags of their own: only the attributes it keeps
# as written are accepted (docs/slopcc/README.md §11), the rest is refused by name.
	.section .init_array,"aw"
	.section .fini_array.5,"aw",@progbits
	.section .preinit_array,"a"
	.section .tdata,"aw",@progbits
	.section .tbss.x,"aw",@nobits
	.section .ldata,"aw",@progbits
	.section .lbss.x,"aw",@nobits
	.section .lrodata,"a",@progbits
	.section .dynamic,"a"
	.section .symtab,"",@progbits
	.section .rela.foo,"a",@progbits
	.section .relro,"aw",@progbits
	.section .gnu.lto_main,"",@progbits
	.section .stabstr,"",@progbits
	.section .gnu.version,"a",@progbits
	.section .debug_info,"",@progbits
	.section .zdebug_line,"",@progbits
	.section .eh_frame,"a",@progbits
	.section .gnu.linkonce.lt.f,"ax",@progbits
