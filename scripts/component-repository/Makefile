# Builds, tests and prepares releases of @COMPONENT@ with the Slopinux SDK that sdk.lock pins.
#
#   make             build and audit the programs in build/bin
#   make check       and run the host tests, the static analysis and a second build
#   make run-tests   boot it in Slopinux in QEMU (KERNEL=... for another kernel)
#   make release     write the unsigned release to build/release and try it with throwaway
#                    keys, also as an update from version 0.0.0; VERSION=X.Y.Z must be the
#                    version that settings.mk names, which is the default. A library's
#                    release is its source archive, which must give the same library
#   make clean       remove build/ and sdk/; needed before another release or SDK
#
# The targets are in sdk/component.mk, and what only @COMPONENT@ needs is in settings.mk.

COMPONENT := @COMPONENT@

.PHONY: all clean
all:

# sdk.lock is one line: the SHA-256 and the URL of the archive. make fetches it if there is
# no sdk/ and then starts again. tar -m: the times in the archive are 0.
sdk/component.mk: sdk.lock
	@set -eu; \
	if [ -e sdk ]; then echo "sdk/ is older than sdk.lock: run make clean" >&2; exit 1; fi; \
	read -r sum url <sdk.lock || [ -n "$$url" ]; file="build/$${url##*/}"; mkdir -p build; \
	if [ ! -e "$$file" ]; then \
	    curl --fail --silent --show-error --location --proto '=https' \
	        --output "$$file.part" "$$url"; \
	    echo "$$sum  $$file.part" | sha256sum --check --strict --quiet; \
	    mv "$$file.part" "$$file"; \
	fi; \
	echo "$$sum  $$file" | sha256sum --check --strict --quiet; \
	tar -xzmf "$$file"

ifneq ($(MAKECMDGOALS),clean)
include sdk/component.mk
endif

clean:
	rm -rf build sdk
