# Sections: the three standard ones exist even when empty and come first; others in
# the order of creation; flags, types and entry sizes; switching back; .ident's
# .comment; .note.GNU-stack.
	.section	.rodata.str1.1,"aMS",@progbits,1
.LC0:
	.string	"ab"
	.section	.rodata.cst16,"aM",@progbits,16
	.p2align 4
.LC1:
	.quad	1, 2
	.section	.text.unlikely,"ax",@progbits
	nop
	.section	.text.startup
	ret
	.section	.rodata
	.byte	1
	.section	.data.rel.local,"aw"
	.byte	2
	.section	.bss.x,"aw",@nobits
	.zero	8
	.section	.text
	hlt
	.section	.rodata.str1.1
	.string	"c"
	.ident	"GCC: (GNU) test"
	.ident	"second"
	.section	.note.GNU-stack,"",@progbits
