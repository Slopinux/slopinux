# Boot test of slopsetup: root starts it in a booted Slopinux, where it is not PID 1 (D-264).
status=0
output=$(slopsetup 2>&1 </dev/null) || status=$?
if [ "$status" -ne 1 ] || [ -n "$output" ]; then
    echo "boot.sl: slopsetup gives status $status and says '$output'"
    exit 1
fi
