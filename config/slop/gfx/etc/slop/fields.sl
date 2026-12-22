# Use the selected Text Fields window, without moving the mouse.
slopui set fields/main/first "Łódź" || exit 1
first=$(slopui get fields/main/first) || exit 1
slopui set fields/main/second "Miasto: $first" || exit 1
echo "second=$(slopui get fields/main/second)"
