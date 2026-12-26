# The kept REBOOT of slopinit's control protocol must restart the machine (D-266): run-qemu.sh sees
# whether it does. What this prints may not come from a later boot.
set -eu
echo "reboot.sl: the kept REBOOT"
slopinit-control-test reboot
