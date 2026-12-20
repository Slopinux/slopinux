# Stage 1 source snapshot

Develop and tag releases in [Slopinux/slophello](https://github.com/Slopinux/slophello).
This tree retains `slophello.c` at `v1.0.0` (`2105b7a523651155cb6ced10ec3f1fd81d8b4520`)
for offline initramfs builds, linker tests and the slopcc bootstrap recipe.
Its SHA-256 is `bf638e443ae09fe623475f488047eafb5ca04174f18eda75898f572e1f6c3ac2`.

Refresh this file from a reviewed upstream tag, update the pin here and run
`make audit-slophello slophello-test run-test run-test-slopcc-package` when
changing the snapshot. The standalone release path is in
[the SPAM channel notes](../docs/spam/LIVE-REPO.md).
