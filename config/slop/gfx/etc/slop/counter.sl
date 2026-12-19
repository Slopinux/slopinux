# Run inside a granted session: slopgfx desktop --control 1 'slopsh /etc/slop/counter.sl' counter
slopui wait counter/main/increment --enabled || exit 1
slopui click counter/main/pause || exit 1
slopui wait counter/main/increment --disabled || exit 1
slopui click counter/main/language || exit 1
echo "translated=$(slopui get counter/main/increment)"
slopui click counter/main/pause || exit 1
slopui wait counter/main/increment --enabled || exit 1
for step in 1 2 3; do
    slopui click counter/main/increment || exit 1
    slopui wait counter/main/value --equals "$step" || exit 1
done
echo "result=$(slopui get counter/main/value)"
