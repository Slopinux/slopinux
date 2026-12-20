# thread-local sections: GNU as completes or keeps other attributes, or warns
	.section .tdata
	.section .tbss
	.section .tdata,"aw",@progbits
	.section .tdata,"awT",@nobits
	.section .tdata,"awxT",@progbits
	.section .tdata.x,"awMT",@progbits,4
	.section .tbss,"awT"
	.section .tbss,"awT",@progbits
	.section .tbss.x,"aw",@nobits
	.section .tbssx,"awT",@nobits
	.section .foo,"awT",@progbits
	.section .data.x,"awT",@progbits
	.section .gnu.linkonce.td.x,"awT",@progbits
	.tls_common x, 4, 4
	.type	x, @tls_object
	.section .tbss.y,"awT",@nobits
	.byte	1
	nop
	.section .tbss.y,"aw"
