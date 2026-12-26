# Boot test of stage10-firstboot: root starts it in a booted Slopinux, where it is not PID 1 (D-264).
status=0
output=$(stage10-firstboot 2>&1 </dev/null) || status=$?
if [ "$status" -ne 1 ] || [ -n "$output" ]; then
    echo "boot.sl: stage10-firstboot gives status $status and says '$output'"
    exit 1
fi
