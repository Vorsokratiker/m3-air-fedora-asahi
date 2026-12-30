#!/bin/bash
# winerun.sh PROGRAM.exe...: a Windows program in the VM: FEX, Wine, DXVK, our driver
# (WINE_D3D=wine uses Wine's own Direct3D; DXVK_LOG_LEVEL, WINEDEBUG are handed on)
W=$HOME/codex/g15-build/muvm; R=$W/wine/root/usr
cat > $W/wine/run.sh <<X
export WINEPREFIX=${PREFIX:-/tmp/prefix} WINEDEBUG=${WINEDEBUG:-fixme-all} WINESERVER=$R/bin/wineserver64 PATH=$R/bin:\$PATH
export WINEDLLPATH=$R/lib64/wine-wow64/wine DXVK_LOG_LEVEL=${DXVK_LOG_LEVEL:-info} DXVK_LOG_PATH=none $WENV
O="winemenubuilder.exe=d;mscoree=d;mshtml=d"
[ -n "$MON" ] && @HOME@/codex/g15-build/muvm/mon.sh &
if [ ! -f \$WINEPREFIX/.ready ]; then
  S=\$WINEPREFIX/drive_c/windows/system32; mkdir -p \$S \$WINEPREFIX/drive_c/windows/syswow64
  cp $W/wine/root/usr/x86_64-w64-mingw32/sys-root/mingw/bin/*.dll \$S/
  cp $W/wine/root/usr/i686-w64-mingw32/sys-root/mingw/bin/*.dll \$WINEPREFIX/drive_c/windows/syswow64/
  WINEDLLOVERRIDES="\$O" $R/lib64/wine-wow64/wine/x86_64-unix/wine wineboot -i; echo "setup took \$SECONDS s"; $R/bin/wineserver64 -w
  cp --remove-destination $W/wine/dxvk64/*.dll \$S/
  touch \$WINEPREFIX/.ready
fi
[ "$WINE_D3D" = wine ] || O="\$O;d3d9,d3d10core,d3d11,dxgi=n"
cd "$PWD"; WINEDLLOVERRIDES="\$O" $R/lib64/wine-wow64/wine/x86_64-unix/wine $*
r=\$?; $R/bin/wineserver64 -k; echo "wine rc=\$r"; exit \$r
X
exec $W/vmx.sh "bash $W/wine/run.sh"
