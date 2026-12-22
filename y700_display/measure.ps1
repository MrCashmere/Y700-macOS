# Run from the host while the Y700 desktop is awake. No screen or key capture.
param([string]$PortName="COM22",[string]$Report)
$ErrorActionPreference="Stop"
function Read-Y700Port([string]$portName,[string]$line,[int]$ms=1600){
$port=[System.IO.Ports.SerialPort]::new($portName,115200,'None',8,'One')
$port.DtrEnable=$true
$port.RtsEnable=$true
$port.ReadBufferSize=1048576
$port.WriteTimeout=1500
try {
$port.Open()
Start-Sleep -Milliseconds 350
if ($line) {$port.Write($line + "`n")}
$w=[Diagnostics.Stopwatch]::StartNew()
$s=[System.Text.StringBuilder]::new()
while($w.ElapsedMilliseconds -lt $ms){[void]$s.Append($port.ReadExisting());Start-Sleep -Milliseconds 50}
$s.ToString().Replace("`r","")
}finally{$port.Dispose()}
}

$id=Read-Y700Port $PortName 'scutil --get LocalHostName' 950
if ($id -notmatch '(?m)^Lenovo-Legion-Y700-Gen-4$'){throw 'Y700 shell unavailable'}
$cmd=@'
(if [[ "$(sysctl -n machdep.erhai_trace_display_on)" == 0 && "$(sysctl -n machdep.erhai_trace_gpu_on)" == 0 ]]; then ioreg -r -c NativeGopDisplay -d1 -l |grep -E "frames-(flipped|copied)"; launchctl asuser 501 sudo -u erhai osascript -l JavaScript -e 'ObjC.import("AppKit");var a=$.NSApplication.sharedApplication;a.setActivationPolicy(1);var s=$.NSScreen.mainScreen.visibleFrame,w=$.NSPanel.alloc.initWithContentRectStyleMaskBackingDefer($.NSMakeRect(s.origin.x+100,s.origin.y+s.size.height-300,580,250),128,2,false);w.hidesOnDeactivate=false;w.ignoresMouseEvents=true;w.level=3;w.backgroundColor=$.NSColor.windowBackgroundColor;var label=$.NSTextField.labelWithString("Y700   •   Display timing test");label.frame=$.NSMakeRect(50,94,490,54);label.font=$.NSFont.systemFontOfSize(26);w.contentView.addSubview(label);w.orderFrontRegardless;w.display;var t=Date.now(),n=0;try{while(Date.now()-t<6500){var dt=(Date.now()-t)/1000;w.setFrameOrigin($.NSMakePoint(s.origin.x+Math.floor((s.size.width-580)*(.5+.41*Math.sin(3.9*dt))),s.origin.y+s.size.height-320+Math.floor(34*Math.sin(5*dt))));n++;var e=a.nextEventMatchingMaskUntilDateInModeDequeue(0xffffffff,$.NSDate.dateWithTimeIntervalSinceNow(.004),$.NSDefaultRunLoopMode,true);if(e&&!e.isNil())a.sendEvent(e);}}finally{w.orderOut(null);}console.log("steps",n,"dt",Date.now()-t);' & wpid=$!; sleep 1.35; if kill -0 "$wpid" 2>/dev/null; then /opt/erhai/bin/erhai-bench frames 4 & fpid=$!; /opt/erhai/bin/erhai-bench trace capture 4; wait "$fpid"; fi; wait "$wpid"; ioreg -r -c NativeGopDisplay -d1 -l |grep -E "frames-(flipped|copied)"; sysctl machdep.erhai_trace_display_on machdep.erhai_trace_gpu_on; fi)
'@
$r=Read-Y700Port $PortName $cmd 9900
$lines=$r -split "`n" | Where-Object { $_ -match '^(\{|\}|  "|shown=|steps |machdep\.erhai_trace_| +"frames-(copied|flipped)")' }
if (!$lines -or $r -notmatch 'avg_fps' -or $r -notmatch 'machdep.erhai_trace_display_on: 0' -or $r -notmatch 'machdep.erhai_trace_gpu_on: 0'){throw "Incomplete timing capture"}
if ($Report) { $lines | Set-Content -LiteralPath $Report -Encoding UTF8 }
$lines | Where-Object {$_ -match 'frames-(flipped|copied)|avg_fps|shown_frames|long_frame|gpu_avg|frame_ms|submit_to_shown_ms|flip_latch_ms|^steps|^shown=|^machdep\.'}
