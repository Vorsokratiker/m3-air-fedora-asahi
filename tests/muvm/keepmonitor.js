// Keeps Doom's window on the external monitor while it starts (at most 30 moves per window)
function ext() { return workspace.screens.find(s => !s.name.startsWith("eDP")); }
function watch(w) {
   if (!String(w.resourceClass).toLowerCase().includes("doomx64")) return;
   let moves = 0;
   const move = () => { const o = ext(); if (o && w.output.name !== o.name && moves++ < 30) workspace.sendClientToScreen(w, o); };
   move();
   w.outputChanged.connect(move);
}
workspace.windowList().forEach(watch);
workspace.windowAdded.connect(watch);
