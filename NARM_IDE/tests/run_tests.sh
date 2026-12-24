#!/bin/sh
# Differential tests: gcc on the PC vs ncc + Unicorn. Usage: sh run_tests.sh [test ...]
cd "$(dirname "$0")"
export MSYS_NO_PATHCONV=1
GCC=${GCC:-/c/msys64/mingw64/bin/gcc}
UP=$(cd ../.. && pwd -W); [ -d "$UP/MPC-2350_Firmware" ] && UP=$UP/MPC-2350_Firmware   # beside the firmware folder, or inside its repository
export PYTHONPATH="${UNICORN_PY:-$UP/build/mmbasic-gpu/python}"
W=${WORK:-work}        # WORK=work2 lets two runs go side by side
mkdir -p $W
tests="$*"
[ -z "$tests" ] && tests=$(ls *.c | sed 's/\.c$//')
pass=0; fail=0
for t in $tests; do
    rm -f $W/out.txt $W/ref.txt
    "$GCC" -w -fpermissive -fno-strict-aliasing -mno-ms-bitfields -o $W/$t.exe $t.c -lm || { echo "FAIL $t (gcc)"; fail=$((fail+1)); continue; }
    (cd $W && ./$t.exe) && mv $W/out.txt $W/ref.txt
    cp $t.c testlib.h $W/
    if ! ../host/ncc_host.exe --root $W /$t.c -o /$t.narm > /dev/null; then echo "FAIL $t (ncc)"; fail=$((fail+1)); continue; fi
    python ../tools/narm_run.py $W/$t.narm --root $W --quiet
    if cmp -s $W/out.txt $W/ref.txt; then pass=$((pass+1)); echo "ok   $t"
    else fail=$((fail+1)); echo "FAIL $t"; diff $W/ref.txt $W/out.txt | head -20; fi
done
echo "$pass passed, $fail failed"
