# _GLOBAL_OFFSET_TABLE_ gets its place at the first TLS operator: after the symbols of the list
# items before it.
	.data
	.quad	y, z+1, x@dtpoff, w
