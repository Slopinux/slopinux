# Long alignment padding in code: from 88 bytes on (more than seven 11-byte NOPs) GNU
# as jumps over the NOPs, with jmp rel8 up to 129 bytes of padding, else jmp rel32.
	.text
# 87 bytes: NOPs only
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	.balign 256
# 88 bytes: jmp rel8 over 86 bytes of NOPs
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	.balign 256
# 129 bytes: jmp rel8 over 127 bytes
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	nop
	nop
	nop
	nop
	nop
	nop
	nop
	.p2align 8
# 130 bytes: jmp rel32 over 125 bytes
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	nop
	nop
	nop
	nop
	nop
	nop
	.p2align 8
# 90 bytes after data: 0x90, then jmp rel8 over 87 bytes
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	nop
	nop
	nop
	nop
	nop
	.byte	0
	.balign 256
# 130 bytes within the maximum skip: jmp rel32
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	movabsq	$0x1122334455667788, %rax
	nop
	nop
	nop
	nop
	nop
	nop
	.p2align 8,,130
	ret
