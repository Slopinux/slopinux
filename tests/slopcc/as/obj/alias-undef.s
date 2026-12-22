# .L aliases of undefined symbols: every relocation names the symbol they reach,
# with the offsets of the .set added.
	.set	.Lx, y
	.set	.Lx4, y+4
	.set	.Lchain, .Lx4+8
	.set	.Lt, t
	.set	.Lt4, t+4
	.weak	w
	.set	.Lw, w-2
	.hidden	h
	.set	.Lh, h
	.text
	call	.Lx
	call	.Lx4
	call	.Lx4+1
	jmp	.Lx
	jmp	.Lx4
	je	.Lx
	je	.Lchain
	call	.Lw
	call	*.Lx(%rip)
	mov	.Lx(%rip), %rax
	mov	.Lchain(%rip), %rax
	lea	.Lh+3(%rip), %rax
	movq	$.Lx4, %rax
	movabsq	$.Lx4+1, %rax
	movl	.Lw(%rax), %ecx
	mov	%fs:.Lt@tpoff, %rax
	mov	%fs:.Lt4@tpoff+8, %rax
	movq	$.Lt4@tpoff, %rax
	mov	.Lt@gottpoff(%rip), %rax
	add	.Lt4@gottpoff(%rip), %rax
	.data
	.quad	.Lx, .Lx4, .Lchain+1, .Lw
	.long	.Lx4
	.byte	.Lx
	.quad	.Lt@dtpoff, .Lt4@dtpoff+1
