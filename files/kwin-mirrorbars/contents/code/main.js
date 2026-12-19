// KWin 6.8.3: when a monitor starts mirroring another screen while windows are being redrawn, one of the
// monitor's screen buffers can keep the old picture in the black bar beside the mirrored picture, and that
// bar then flickers on every other frame. A full repaint once the switch has settled clears the bars in all
// buffers; a full repaint during the switch does not reach every buffer. Effect scripts have no timer, so an
// animation that changes nothing on the bottom window serves as one.
"use strict";
var delays = [700, 2000];
function repaint() {
    effects.addRepaintFull();
    var windows = effects.stackingOrder;
    if (windows.length == 0)
        return;
    for (var i = 0; i < delays.length; i++)
        animate({window: windows[0], duration: delays[i], animations: [{type: Effect.Generic, from: 0, to: 0}]});
}
effect.animationEnded.connect(function () { effects.addRepaintFull(); });
effects.screenAdded.connect(repaint);
effects.screenRemoved.connect(repaint);
effects.virtualScreenGeometryChanged.connect(repaint);
effects.virtualScreenSizeChanged.connect(repaint);
