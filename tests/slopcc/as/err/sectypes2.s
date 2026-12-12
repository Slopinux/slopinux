# Section names GNU as gives a type or flags of their own (continued from sectypes.s):
# attributes GNU as would change for the names slopas models.
	.section .text.x,"a",@progbits
	.section .text.y,"",@progbits
	.section .text.z,"axw",@progbits
	.section .init,"x"
	.section .data.x,"a"
	.section .data.rel.ro,"aw",@nobits
	.section .rodata.x,"",@progbits
	.section .rodata1,"aMS",@progbits,1
	.section .bss.x,"aw"
	.section .bss.y,"a",@nobits
	.section .noinit,"aw",@progbits
	.section .gnu.linkonce.b.x,"aw"
	.section .note.foo,"a"
	.section .note.bar,"aw",@note
	.section .notes,"aMS",@progbits,1
	.section .text,"axM",@progbits,1
	.section .persistent,"a"
	.section .gnu.linkonce.n.x,"aw"
	.section .gnu.linkonce.p.x,"a",@progbits
