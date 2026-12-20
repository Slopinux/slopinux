# Sections that together grow past the size limit through alignment padding: the
# error names the alignment that ends beyond it
	.section .a,"a"
	.byte	1
	.p2align 27
	.section .b,"a"
	.byte	1
	.p2align 27
	.section .c,"a"
	.byte	1
	.p2align 27
	.byte	1
	.p2align 4
