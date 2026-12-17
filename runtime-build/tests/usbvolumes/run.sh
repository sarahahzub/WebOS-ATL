#!/bin/bash
# Usage: bash run.sh /path/to/patched/atl
# Exercise real Linux mount boundaries in a disposable container, never on host USB.
set -eu
src=$(realpath "$1/src/api-impl/android/os")
here=$(dirname "$(realpath "$0")")
docker run --rm -i --network none --entrypoint sh \
  -v "$src:/os:ro" -v "$here:/test:ro" \
  --tmpfs /tmp/usb/sdb/sdb1:ro,size=1m --tmpfs /tmp/usb/sda/sda1:size=1m \
  --tmpfs /tmp/usb/atl-store/apps:size=1m --tmpfs /tmp/usb/direct:size=1m \
  "${ATL_TEST_IMAGE:-atl32-cts:base}" -es <<'SH'
export PATH=/opt/jdk8/bin:$PATH
mkdir -p /tmp/test /tmp/internal /tmp/usb/sda/sda10 /tmp/usb/direct/folder
cd /tmp/test
ln -s /tmp/usb/sda /tmp/usb/alias
ln -s /tmp/usb/sda/sda1 /tmp/usb/sda/alias
# Replace only the native app directory provider and Android platform dependencies.
sed 's/private static native String native_get_app_data_dir();/private static String native_get_app_data_dir() { return "\/tmp\/internal"; }/' /os/Environment.java > Environment.java
echo 'package android.content; public class Context {}' > Context.java
echo 'package android.os; public class UserHandle { public static UserHandle OWNER; public static int myUserId(){return 0;} }' > UserHandle.java
echo 'package android.os; public class StatFs { public StatFs(String s){} public long getAvailableBytes(){return 0;} }' > StatFs.java
echo 'package android.util; public class Log { public static void w(String...s){} public static void wtf(String t,String m,Throwable e){} }' > Log.java
echo 'package android.system; public class StructStat { public long st_dev; public int st_mode; }' > StructStat.java
echo 'package android.system; public class OsConstants { public static boolean S_ISDIR(int mode){return (mode & 0170000)==0040000;} }' > OsConstants.java
echo 'package android.system; public class ErrnoException extends Exception {}' > ErrnoException.java
cat > Os.java <<'JAVA'
package android.system;
import java.nio.file.*;
public class Os {
    public static StructStat lstat(String path) throws ErrnoException {
        try {
            java.util.Map<String,Object> attrs = Files.readAttributes(Paths.get(path), "unix:dev,mode", LinkOption.NOFOLLOW_LINKS);
            StructStat st = new StructStat();
            st.st_dev = (long)attrs.get("dev");
            st.st_mode = (int)attrs.get("mode");
            return st;
        } catch (java.io.IOException e) { throw new ErrnoException(); }
    }
}
JAVA
javac -d . *.java /os/storage/StorageManager.java /os/storage/StorageVolume.java /test/Check.java
java -ea Check
SH
