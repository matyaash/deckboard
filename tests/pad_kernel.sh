#!/bin/bash
# Runs tests/pad_kernel.c on a real kernel in a virtual machine, for machines that
# cannot create gamepads themselves. Needs qemu, cpio and a kernel with its joydev module.
# usage: tests/pad_kernel.sh VMLINUZ JOYDEV_KO
set -euo pipefail
cd "$(dirname "$0")/.."
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
mkdir "$t/root" "$t/root/dev" "$t/root/proc" "$t/root/sys"
${CC:-cc} -std=gnu11 -O2 -Wall -static -o "$t/root/init" tests/pad_kernel.c src/pad.c -lm
case $2 in *.zst) zstd -dqo "$t/root/joydev.ko" "$2" ;; *) cp "$2" "$t/root/joydev.ko" ;; esac
(cd "$t/root" && find . | cpio -o -H newc --quiet) >"$t/initrd"
timeout 100 qemu-system-x86_64 -m 512 -nographic -no-reboot -kernel "$1" -initrd "$t/initrd" \
	-append "console=ttyS0 quiet loglevel=3 panic=-1 rdinit=/init" | tr -d '\r' | tee "$t/out" | grep -E "ok  |FAIL|KERNEL|anic"
grep -q "KERNEL TEST PASSED" "$t/out"
