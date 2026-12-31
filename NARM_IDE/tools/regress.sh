#!/bin/sh
# Regression check for compiler refactors that must not change the output:
# the reference compiler (build/ref/ncc_ref.exe, frozen from an earlier
# version) and the current host/ncc_host.exe compile the same corpus, and
# every image and every message must be identical.
#
#   sh tools/regress.sh [ncc_host.exe]
#
# Make the reference once with:
#   mkdir -p build/ref/src && cp ncc/*.tch ncc/ncc_cli.tc host/ncc_host.c build/ref/src/
#   sed -i 's#"../ncc/ncc.tch"#"ncc.tch"#' build/ref/src/ncc_host.c
#   gcc -O1 -fno-strict-aliasing -w -o build/ref/ncc_ref.exe build/ref/src/ncc_host.c
cd "$(dirname "$0")/.."
export MSYS_NO_PATHCONV=1
NEW=${1:-host/ncc_host.exe}
REF=build/ref/ncc_ref.exe
R=build/regress
rm -rf $R && mkdir -p $R/tests $R/err $R/ide $R/lib $R/ncc $R/console
cp tests/*.c tests/testlib.h $R/tests/
cp tests/err/*.c $R/err/
cp ide/*.[ch] $R/ide/ && cp lib/console.h lib/con_font.h $R/lib/
cp build/ref/src/*.tch build/ref/src/ncc_cli.tc $R/ncc/
[ -f build/ref/src/ncc_vm.tch ] || cp ncc/ncc_vm.tch $R/ncc/      # the IDE includes it
cp build/console/hello.c lib/con_font.h $R/console/ && cp lib/console.h $R/console/console.h

# "file [options]" lines
list=$R/list.txt
: > $list
for f in $R/tests/*.c $R/err/*.c $R/console/hello.c; do echo "${f#$R}" >> $list; done
echo "/ide/ide.c --stack 32768" >> $list
echo "/ncc/ncc_cli.tc --stack 65536 --name ncc" >> $list
[ -n "$EXTRA" ] && cat "$EXTRA" >> $list

pass=0; fail=0
while read -r src opts; do
    base=${src%.c}
    "$REF" --root $R $opts -o $base.ref.narm $src > $R/ref.out 2> $R/ref.err; rs=$?
    "$NEW" --root $R $opts -o $base.new.narm $src > $R/new.out 2> $R/new.err; ns=$?
    sed -i 's/\.ref\.narm/.narm/' $R/ref.out; sed -i 's/\.new\.narm/.narm/' $R/new.out
    ok=1
    [ $rs = $ns ] || ok=0
    cmp -s $R/ref.out $R/new.out || ok=0
    cmp -s $R/ref.err $R/new.err || ok=0
    if [ $rs = 0 ]; then cmp -s $R$base.ref.narm $R$base.new.narm || ok=0; fi
    if [ $ok = 1 ]; then pass=$((pass+1)); else
        fail=$((fail+1)); echo "DIFF $src (status $rs vs $ns)"
        diff $R/ref.err $R/new.err | head -5; diff $R/ref.out $R/new.out | head -3
    fi
done < $list
echo "regress: $pass same, $fail different"
[ $fail = 0 ]
