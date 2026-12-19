# .set aliases of labels in mergeable sections: the relocation names the symbol written in the
# operand, and no other; the alias's own offset is not an addend. The call is PLT32 only
# where its target was not yet a label.
	.section	.rodata.cst8,"aM",@progbits,8
	.quad	0
.Lq:	.quad	1, 2
v:	.quad	3, 4
	.set	a, .Lq
	.set	a4, .Lq+4
	.set	.Lb, .Lq
	.set	.Lb4, .Lq+4
	.set	av, v+8
	.set	.Lunused, .Lq
	.set	aa, a
	.set	aaa, aa+8
	.text
	lea	a(%rip), %rax
	lea	a4(%rip), %rax
	lea	.Lb4(%rip), %rax
	lea	.Lb4+4(%rip), %rax
	movq	$av, %rax
	movq	$av+1, %rax
	movq	$.Lb, %rax
	movq	$.Lb4, %rax
	call	a
	call	.Lb
	call	aa
	call	aaa
	call	late
	call	.Llate
	jmp	av
	je	a4+4
	.data
	.quad	a, a4, .Lb, .Lb4, av
	.quad	a+1, a4+1, .Lb4-4
	.set	late, .Lq
	.set	.Llate, v
