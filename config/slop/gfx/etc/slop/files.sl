# Select a file, inspect it by name, then return to its parent directory.
slopui set files/main/path /etc/slop || exit 1
slopui click files/main/refresh || exit 1
slopui set files/main/selection alpha.png || exit 1
echo "selected=$(slopui get files/main/selection)"
slopui click files/main/up || exit 1
echo "parent=$(slopui get files/main/path)"
slopui set files/main/selection slop || exit 1
echo "files-ready"
