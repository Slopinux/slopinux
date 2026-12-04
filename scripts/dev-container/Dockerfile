# Slopinux development container: the build host of docs/DEPENDENCIES.md as an image,
# for machines that are not x86_64 Arch Linux (see D-040).
#
# Build:  docker build --platform linux/amd64 -t slopinux-dev scripts/dev-container
# Use:    scripts/dev-container/run.sh make check
#
# Build-time tooling only. Nothing from this image enters a Slopinux image except the
# kernel that QEMU boots (D-010).
FROM archlinux:latest

# pacman's download sandbox (seccomp) does not work when x86_64 is emulated on another
# architecture, which is the case this image exists for.
RUN sed -i 's/^#DisableSandbox/DisableSandbox/' /etc/pacman.conf \
    && grep -q '^DisableSandbox' /etc/pacman.conf \
    && pacman -Syu --noconfirm --needed \
        gcc binutils make python git cpio diffutils grep sed findutils coreutils \
        rust qemu-system-x86 qemu-system-x86-firmware strace linux-zen e2fsprogs \
    && rm -rf /var/cache/pacman/pkg/*

# D-010 names the kernel by the path mkinitcpio keeps on an Arch host. The container
# has no mkinitcpio, so point that path at the image the package installed.
RUN set -e; k=$(ls /usr/lib/modules/*/vmlinuz | head -n 1); \
    mkdir -p /boot; ln -sf "$k" /boot/vmlinuz-linux-zen; ls -l /boot/vmlinuz-linux-zen

# The test VM (vm-run.sh): the "host" test suites run in a QEMU guest booted from this
# image's own userland, so that they execute on a real x86_64 Linux kernel wherever
# the container itself runs. The guest's root filesystem is this image without the
# compilers; the kernel has ext4 and virtio-blk built in, so no initramfs is needed.
RUN useradd -m -u 1000 slop
COPY vm-guest-init /usr/local/sbin/slop-vm-init
RUN set -e; chmod 755 /usr/local/sbin/slop-vm-init; mkdir -p /vm /tmp/stage; \
    tar --one-file-system -C / --exclude=./vm --exclude=./tmp/stage \
        --exclude=./usr/lib/rustlib --exclude=./usr/lib/gcc --exclude=./usr/share/qemu \
        --exclude=./usr/share/doc --exclude=./usr/share/man -cf - . \
        | tar -C /tmp/stage -xf -; \
    mkdir -p /tmp/stage/proc /tmp/stage/sys /tmp/stage/dev /tmp/stage/run /tmp/stage/tmp; \
    mke2fs -q -t ext4 -d /tmp/stage /vm/rootfs.ext4 3G; rm -rf /tmp/stage; ls -lh /vm

WORKDIR /src
