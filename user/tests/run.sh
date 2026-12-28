#!/bin/sh
# Run with 'make test', which builds obj/test/host first.
# Every tests/*.py must print the same thing here as in real Python.
# tests/scone/*.py cover what's deliberately different, against a saved .out file.
ulimit -s 65536
failed=0
check() {
    if diff "$1" "$2" > obj/test/diff; then echo "ok   $3"
    else echo "FAIL $3"; head -20 obj/test/diff; failed=1; fi
}
for t in tests/*.py; do
    python3 "$t" < /dev/null > obj/test/want 2> /dev/null
    timeout 30 ./obj/test/host "$t" < /dev/null > obj/test/got 2>&1
    check obj/test/want obj/test/got "$t"
done
for t in tests/scone/*.py tests/scone/package/main.py; do
    timeout 30 ./obj/test/host "$t" < /dev/null > obj/test/got 2>&1
    check "${t%.py}.out" obj/test/got "$t"
done
./obj/test/mkdisk obj/test/disk.img 40
./obj/test/fat32 obj/test/disk.img 2000 || failed=1
for size in 40 300; do          # and empty ones, which it formats
    rm -f obj/test/disk.img
    truncate -s ${size}M obj/test/disk.img
    ./obj/test/fat32 obj/test/disk.img 2000 || failed=1
done
rm -f obj/test/disk.img
exit $failed
