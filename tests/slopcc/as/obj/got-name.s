# _GLOBAL_OFFSET_TABLE_ named in the input where GNU as writes ordinary relocations.
	.text
	call	_GLOBAL_OFFSET_TABLE_
	jmp	_GLOBAL_OFFSET_TABLE_
	je	_GLOBAL_OFFSET_TABLE_
	movb	$_GLOBAL_OFFSET_TABLE_, %al
	movw	$_GLOBAL_OFFSET_TABLE_, %ax
	.data
	.byte	_GLOBAL_OFFSET_TABLE_
	.value	_GLOBAL_OFFSET_TABLE_+1
	.set	.Lg, _GLOBAL_OFFSET_TABLE_
	.byte	.Lg+2
