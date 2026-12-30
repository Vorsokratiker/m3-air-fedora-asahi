#!/bin/bash
# in the VM: what the busiest rundll32 does, every 100 ms for a while
exec > @HOME@/codex/g15-build/muvm/mon2.out 2>&1
sleep 25
p=$(ps -eo pid,args --sort=-time | grep '[r]undll32.exe setupapi' | head -1 | awk '{print $1}')
echo "pid $p"; ls -l /proc/$p/fd | awk '{print $9,$10,$11}'
for i in $(seq 40); do for t in /proc/$p/task/*; do echo "$(basename $t) $(cut -d' ' -f1-5 $t/syscall) $(cat $t/wchan)"; done; grep -H pos /proc/$p/fdinfo/* | awk '$2>0' | sed 's#/proc/[0-9]*/fdinfo/##' | tr '\n' ' '; echo; sleep .1; done
grep -E "Threads|ctxt" /proc/$p/status; cat /proc/$p/io
