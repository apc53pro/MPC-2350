#!/bin/sh
# Big-program test: a generated program past every old fixed limit
# (tools/gen_big.py), compiled by gcc and by ncc, run under Unicorn; the
# outputs must match. A second ncc build with a small page cache (8 pages), a 4 KB
# source window and 16-byte string pieces must produce the same image.
#
#   sh tools/big_test.sh [NFUNCS]
cd "$(dirname "$0")/.."
export MSYS_NO_PATHCONV=1
GCC=${GCC:-/c/msys64/mingw64/bin/gcc}
UP=$(cd .. && pwd -W); [ -d "$UP/MPC-2350_Firmware" ] && UP=$UP/MPC-2350_Firmware   # beside the firmware folder, or inside its repository
export PYTHONPATH="${UNICORN_PY:-$UP/build/mmbasic-gpu/python}"
B=build/big
rm -rf $B && mkdir -p $B
python tools/gen_big.py $B ${1:-4000} || exit 1
cp tests/testlib.h $B/
"$GCC" -w -fpermissive -fno-strict-aliasing -o $B/big.exe $B/big.c || { echo "FAIL (gcc)"; exit 1; }
(cd $B && ./big.exe) && mv $B/out.txt $B/ref.txt
NCC_STATS=1 host/ncc_host.exe --root $B -o /big.narm /big.c || { echo "FAIL (ncc)"; exit 1; }
python tools/narm_run.py $B/big.narm --root $B --quiet
if cmp -s $B/out.txt $B/ref.txt; then echo "big: output matches gcc"; cat $B/out.txt
else echo "FAIL big: output differs"; diff $B/ref.txt $B/out.txt | head; exit 1; fi
ls $B/ncc_s*.tmp 2>/dev/null && { echo "FAIL big: swap files left behind"; exit 1; }
if [ "$STRESS" != 0 ]; then
    "$GCC" -O1 -fno-strict-aliasing -w -DNCC_VM_FRAMES=${STRESS_FRAMES:-8} -DNCC_SRC_WIN=4096 -DNCC_STR_MAX=16 -o build/ncc_stress.exe host/ncc_host.c || exit 1
    NCC_STATS=1 build/ncc_stress.exe --root $B -o /big2.narm /big.c || { echo "FAIL (stress ncc)"; exit 1; }
    cmp -s $B/big.narm $B/big2.narm && echo "big: stress build gives the same image" || { echo "FAIL big: stress image differs"; exit 1; }
    ls $B/ncc_s*.tmp 2>/dev/null && { echo "FAIL big: swap files left behind"; exit 1; }
fi
exit 0
