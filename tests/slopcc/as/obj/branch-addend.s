# Calls and jumps to symbols: R_X86_64_PLT32 only when the target is written without an
# addend, R_X86_64_PC32 with one (as GNU as), for undefined, global and weak symbols.
	.text
	call	ext
	call	ext+4
	call	ext-4
	call	ext+0
	jmp	ext+4
	je	ext+4
	jne	ext
	.globl	g
g:	ret
	call	g+1
	call	g
	.weak	w
w:	ret
	jmp	w+2
	jmp	w
