#!/bin/sh
# bootimage.sh: build the ART boot image for the relocatable runtime (NR_RT) into NR_BI.
set -e
# stop leftover runtime processes of this user; the pattern is anchored so it only
# matches the runtime loader itself, not shells that mention the path
pkill -u "$(id -u)" -f "^/tmp/atlnr/atl/sys/lib/ld-linux" || true
R=/tmp/atlnr/atl
ln -sfn ${NR_RT:-$HOME/nr/app/rt}/atl $R
O=${NR_BI:-$HOME/nr/bi}; rm -rf $O; mkdir -p $O
A=""
for j in core-oj apachehttp apache-xml bouncycastle core-junit core-libart hamcrest junit-runner okhttp wolfssljni; do
  A="$A --dex-file=$R/lib/java/dex/art/$j-hostdex.jar --dex-location=$R/lib/java/dex/art/$j-hostdex.jar"
done
cd $O
# no debug information: it was more than half of the .oat files and nothing on the TV reads it
time $R/sys/lib/ld-linux.so.3 --library-path $R/lib:$R/lib/art:$R/sys/lib $R/bin/.elf/dex2oat --image=$O/boot.art $A --oat-file=$O/boot.oat --instruction-set=arm --instruction-set-features=-div,-atomic_ldrd_strd,-armv8a --base=0x60f07000 --no-generate-debug-info --no-generate-mini-debug-info --host > $O/log.txt 2>&1 || { tail -20 $O/log.txt; exit 1; }
tail -3 $O/log.txt; ls -la $O | head -40
