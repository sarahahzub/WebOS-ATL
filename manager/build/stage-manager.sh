#!/bin/sh
# Stage only the Python manager and its resources. Native tools and Python
# itself are installed separately by build.sh.
set -eu
dest=${1:?usage: stage-manager.sh BIN_DIRECTORY}
mkdir -p "$dest/assets"
dest=$(cd "$dest" && pwd)
cd "$(dirname "$0")/manager"
cp nrmgr.py apkinfo.py atlicon.py bundleapk.py engdump.py manager_assets.py qrcodegen.py report.py atlfont.dat "$dest/"
cp assets/*.sh assets/*.html assets/*.css assets/*.js "$dest/assets/"
