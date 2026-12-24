#!/bin/sh
# Self-hosting check for ncc:
#   1. gcc builds ncc_host; ncc_host compiles ncc_cli.tc -> stage1.narm
#   2. stage1 (ARM, under Unicorn) compiles ncc_cli.tc -> stage2.narm; must equal stage1
#   3. NARMCC builds ncc_cli.tc -> narmcc_ncc.narm, which must also produce stage1
cd "$(dirname "$0")/.."
export MSYS_NO_PATHCONV=1
GCC=${GCC:-/c/msys64/mingw64/bin/gcc}
UP=$(cd .. && pwd -W); [ -d "$UP/MPC-2350_Firmware" ] && UP=$UP/MPC-2350_Firmware   # beside the firmware folder, or inside its repository
export PYTHONPATH="${UNICORN_PY:-$UP/build/mmbasic-gpu/python}"
NARMCC=${NARMCC:-$(cd ../Compiler_For_NARM && pwd)/narmcc.exe}
set -e
"$GCC" -O1 -fno-strict-aliasing -w -o host/ncc_host.exe host/ncc_host.c
mkdir -p build/boot
cp ncc/*.tch ncc/ncc_cli.tc build/boot/
cd build/boot
../../host/ncc_host.exe --root . /ncc_cli.tc -o /stage1.narm --stack 65536 --name ncc
printf '0\n/ncc_cli.tc\n/stage2.narm\n--stack 65536\n--name ncc\n' > ncc_args.txt
python ../../tools/narm_run.py stage1.narm --root . --quiet
cmp stage1.narm stage2.narm
echo "stage2 == stage1 (ncc built by ncc reproduces itself)"
"$NARMCC" ncc_cli.tc -o narmcc_ncc.narm --stack-bytes 65536 --preemptive -O1 > /dev/null
printf '0\n/ncc_cli.tc\n/stage2n.narm\n--stack 65536\n--name ncc\n' > ncc_args.txt
python ../../tools/narm_run.py narmcc_ncc.narm --root . --quiet
cmp stage1.narm stage2n.narm
echo "NARMCC-built ncc produces the same image"
cp stage1.narm ../ncc.narm
