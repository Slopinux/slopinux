# Variables of slopnet. The top Makefile reads every vars.mk before any rules.mk.

# Stage 9: slopnet network configuration and diagnostics.
SLOPNET_OBJS := $(OBJ)/slopnet/main.o $(OBJ)/slopnet/util.o \
                $(OBJ)/slopnet/netlink.o $(OBJ)/slopnet/link.o $(OBJ)/slopnet/addr.o \
                $(OBJ)/slopnet/route.o $(OBJ)/slopnet/config.o $(OBJ)/slopnet/ping.o \
                $(OBJ)/slopnet/connect.o $(OBJ)/slopnet/lookup.o $(OBJ)/slopnet/check.o \
                $(OBJ)/slopnet/dhcpmsg.o $(OBJ)/slopnet/dhcp.o $(OBJ)/slopnet/dhcp_io.o \
                $(OBJ)/slopnet/resolvfile.o
SLOPNET       := $(BIN)/slopnet
SLOPNET_AUDIT := $(BUILD)/.audit-slopnet
# The netlink and DHCP parsers and the DHCP state machine, with UBSan traps, linked
# into one test program: hand-made cases (`unit`) and generated inputs (`fuzz`; D-069).
# The DNS parser is in sloplibc and tested by resolv-test.
SLOPNET_PARSER_TEST_OBJS := $(OBJ)/ubsan/slopnet/netlink.o \
                            $(OBJ)/ubsan/slopnet/dhcpmsg.o $(OBJ)/ubsan/slopnet/dhcp.o \
                            $(OBJ)/ubsan/slopnet/resolvfile.o $(OBJ)/ubsan/slopnet/util.o \
                            $(OBJ)/ubsan/slopnet/config.o $(OBJ)/ubsan/slopnet/link.o \
                            $(OBJ)/ubsan/slopnet/addr.o $(OBJ)/ubsan/slopnet/route.o \
                            $(OBJ)/ubsan/tests/slopnet/parser-test.o
SLOPNET_PARSER_TEST       := $(BIN)/slopnet-parser-test
SLOPNET_PARSER_TEST_AUDIT := $(BUILD)/.audit-slopnet-parser-test
SLOPNET_FUZZ_CASES        := 12000
# sloplibc's resolver (slopresolv.h, D-074) with UBSan traps: the DNS parser's
# Stage 9 #7: slopinit with slopnet, a virtio card driver from KERNEL's own modules
# (D-071) and the network selftest.
SLOPNET_INITRAMFS    := $(BUILD)/slopnet-initramfs.cpio
ROOTFS_SLOPNET       := $(BUILD)/rootfs-slopnet
SLOPNET_CONFIG       := config/slop/services-net
SLOPNET_GUEST        := tests/slopnet/guest
# Criterion 7: the same image, but eth0 is configured by `slopnet dhcp`.
SLOPNET_DHCP_INITRAMFS := $(BUILD)/slopnet-dhcp-initramfs.cpio
ROOTFS_SLOPNET_DHCP    := $(BUILD)/rootfs-slopnet-dhcp
SLOPNET_DHCP_CONFIG    := config/slop/services-net-dhcp
NET_MODULES          := virtio_pci virtio_net
NET_KMODS            := $(BUILD)/kmods-net
