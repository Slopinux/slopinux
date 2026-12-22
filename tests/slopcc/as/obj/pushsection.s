# .pushsection and .popsection, as a file-scope __asm__ uses them
	.byte	1
	.pushsection .rodata
	.balign 8
index:	.quad	1
	.pushsection .x,"aw",@progbits
	.byte	2
	.section .y,"a"
	.byte	3
	.popsection
	.byte	4
	.popsection
	.byte	5
	.pushsection .x
	.byte	6
