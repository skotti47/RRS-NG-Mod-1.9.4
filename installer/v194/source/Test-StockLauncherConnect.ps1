$ErrorActionPreference='Stop';[Console]::OutputEncoding=[Text.Encoding]::UTF8
$p='E:\RRS_Dev\rrs_ng_mod_20261226\v194';$f="$p\fixture";$lp=$null
function FixtureProcs { @(Get-CimInstance Win32_Process | Where-Object {$_.ExecutablePath -and $_.ExecutablePath.StartsWith($f+'\',[StringComparison]::OrdinalIgnoreCase) -and $_.Name -in @('launcher.exe','simulator.exe','viewer.exe','route-map.exe')}) }
function GetText([string]$path){if(!(Test-Path -LiteralPath $path)){return ''};try{$fs=[IO.FileStream]::new($path,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite);try{$sr=[IO.StreamReader]::new($fs);try{return $sr.ReadToEnd()}finally{$sr.Dispose()}}finally{$fs.Dispose()}}catch{return ''}}
if(Get-CimInstance Win32_Process|Where-Object {$_.Name -in @('launcher.exe','simulator.exe','viewer.exe','route-map.exe','RRSNGLauncher.exe')}){throw 'Game/launcher in use: no test started'}
if([Net.NetworkInformation.IPGlobalProperties]::GetIPGlobalProperties().GetActiveTcpListeners()|Where-Object Port -eq 1992){throw 'Port 1992 in use'}
$cfg="$f\cfg\tcp-server.xml";$t=Get-Content -LiteralPath $cfg -Raw -Encoding UTF8;$t=$t.Replace('<port>22194</port>','<port>1992</port>');Set-Content -LiteralPath $cfg -Value $t -Encoding UTF8
if(Test-Path -LiteralPath "$f\logs\viewer.log"){Move-Item -LiteralPath "$f\logs\viewer.log" -Destination "$p\prior-help-viewer.log" -Force}
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type -TypeDefinition @"
using System; using System.Collections.Generic; using System.Runtime.InteropServices; using System.Text;
public class RRSWindows { public delegate bool EnumWindowsProc(IntPtr h,IntPtr l); [DllImport("user32.dll")]static extern bool EnumWindows(EnumWindowsProc cb,IntPtr l); [DllImport("user32.dll")]static extern uint GetWindowThreadProcessId(IntPtr h,out uint p); [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetWindowText(IntPtr h,StringBuilder s,int n); [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l); public static IntPtr[] ForPid(uint pid){var result=new List<IntPtr>(); EnumWindows((h,l)=>{uint p;GetWindowThreadProcessId(h,out p);if(p==pid){var s=new StringBuilder(1024);GetWindowText(h,s,s.Capacity);if(s.Length>0)result.Add(h);}return true;},IntPtr.Zero);return result.ToArray();} }
"@
try {
 $sv=Start-Process -FilePath "$f\bin\simulator.exe" -WorkingDirectory "$f\bin" -ArgumentList @('--route=experimental-polygon_v2.0','--scenario=startup') -WindowStyle Hidden -PassThru
 $sw=[Diagnostics.Stopwatch]::StartNew();while(!([Net.NetworkInformation.IPGlobalProperties]::GetIPGlobalProperties().GetActiveTcpListeners()|Where-Object Port -eq 1992)){if($sv.HasExited -or $sw.Elapsed.TotalSeconds -gt 30){throw 'Isolated stock server did not start'};Start-Sleep -Milliseconds 200};"Stock server ready $([math]::Round($sw.Elapsed.TotalSeconds,1))s"
 $lp=Start-Process -FilePath "$f\bin\launcher.exe" -WorkingDirectory "$f\bin" -WindowStyle Hidden -PassThru
 $button=$null;$tabSelected=$false
 for($i=0;$i -lt 20 -and !$button;$i++){
   if($lp.HasExited){throw "Stock launcher exited $($lp.ExitCode)"}
   foreach($h in [RRSWindows]::ForPid([uint32]$lp.Id)){
    try{$e=[Windows.Automation.AutomationElement]::FromHandle($h);if($e.Current.Name -notmatch 'Russian Railway Simulator'){continue};if(!$tabSelected){$cond=New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::NameProperty,'Подключение к серверу');$tab=$e.FindFirst([Windows.Automation.TreeScope]::Descendants,$cond);if($tab){$tab.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Select();$tabSelected=$true;Start-Sleep -Milliseconds 350;"Selected connection tab"}};$cond=New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ControlTypeProperty,[Windows.Automation.ControlType]::Button);$buttons=$e.FindAll([Windows.Automation.TreeScope]::Descendants,$cond);foreach($b in $buttons){if($b.Current.IsEnabled -and ($b.Current.AutomationId -match 'pbConnectViewer' -or ($tabSelected -and $b.Current.Name -match '(?i)запуск вьювера|start viewer'))){$button=$b;break}}}catch{"UIA: $($_.Exception.Message)"}
   }; if(!$button){Start-Sleep -Milliseconds 250}
 }
 if(!$button){foreach($h in [RRSWindows]::ForPid([uint32]$lp.Id)){try{$e=[Windows.Automation.AutomationElement]::FromHandle($h);$all=$e.FindAll([Windows.Automation.TreeScope]::Descendants,[Windows.Automation.Condition]::TrueCondition);foreach($b in $all){if($b.Current.Name){"$($b.Current.Name) [$($b.Current.ControlType.ProgrammaticName)] $($b.Current.IsEnabled) $($b.Current.AutomationId)"}}}catch{}};throw 'Stock launcher connection button not available'}
 "Stock launcher invoked: $($button.Current.Name) $($button.Current.AutomationId)"
 $pattern=$button.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern);$pattern.Invoke()
 $ready=$false;$watch=[Diagnostics.Stopwatch]::StartNew();$seen=@{}
 while($watch.Elapsed.TotalSeconds -lt 60){$log=GetText "$f\logs\viewer.log";foreach($s in @('Process started with command line','Connected to server...OK','Got info about','NG turnout snapshot:','NG turnout stream ready:','NG local session season locked','NG memory policy')){if(!$seen.ContainsKey($s) -and $log.Contains($s)){$seen[$s]=$true;"$([math]::Round($watch.Elapsed.TotalSeconds,1))s $s"}};if($log.Contains('NG turnout stream ready:') -and $log.Contains('Got info about') -and $log.Contains('NG local session season locked')){$ready=$true;break}; Start-Sleep -Milliseconds 500}
 FixtureProcs|Select ProcessId,Name,ExecutablePath,CommandLine|Format-List
 if(!$ready){throw 'Stock launcher connected-game smoke timed out'}
 $log=GetText "$f\logs\viewer.log";($log -split "`n") |Where-Object {$_ -match 'Process started with command line|Got info about|NG turnout snapshot|NG turnout stream ready|NG local session season locked|NG memory policy|NG.*weather|NG.*cab motion'} |Select -First 24
 Start-Sleep -Seconds 4
 'STOCK LAUNCHER GAME SMOKE PASS'
} finally {
 # Close only windows owned by isolated fixture PIDs. Never touch another game.
 foreach($pr in (FixtureProcs|Where-Object {$_.Name -eq 'viewer.exe' -and $_.ExecutablePath -match '\\rrs-ng-mod\\'})){foreach($h in [RRSWindows]::ForPid([uint32]$pr.ProcessId)){[RRSWindows]::PostMessage($h,0x10,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null}}
 Start-Sleep -Seconds 2
 if($lp -and !$lp.HasExited){foreach($h in [RRSWindows]::ForPid([uint32]$lp.Id)){[RRSWindows]::PostMessage($h,0x10,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null};$lp.WaitForExit(4000)|Out-Null}
 foreach($pr in (FixtureProcs)){Stop-Process -Id $pr.ProcessId -ErrorAction SilentlyContinue}
 Start-Sleep -Milliseconds 500
 if(FixtureProcs){throw 'Fixture process remains'}
}


