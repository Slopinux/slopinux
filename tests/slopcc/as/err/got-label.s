# _GLOBAL_OFFSET_TABLE_ cannot be defined by the file (D-142 choice 35): GNU as treats the name
# specially even then, depending on what came before.
	.data
_GLOBAL_OFFSET_TABLE_:
	.quad	_GLOBAL_OFFSET_TABLE_
	.set	_GLOBAL_OFFSET_TABLE_, 5
_GLOBAL_OFFSET_TABLE_ = x
	.comm	_GLOBAL_OFFSET_TABLE_, 8, 8
	.local	_GLOBAL_OFFSET_TABLE_
