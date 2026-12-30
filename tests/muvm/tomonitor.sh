#!/bin/bash
# tomonitor.sh: keep Doom's window on the external monitor until the next login (KWin script keepmonitor.js); "off" ends that
q=qdbus-qt6; s="org.kde.KWin /Scripting org.kde.kwin.Scripting"; $q $s.unloadScript doommonitor > /dev/null; [ "$1" = off ] && exit
id=$($q $s.loadScript $HOME/codex/g15-build/muvm/keepmonitor.js doommonitor); $q org.kde.KWin /Scripting/Script$id org.kde.kwin.Script.run
