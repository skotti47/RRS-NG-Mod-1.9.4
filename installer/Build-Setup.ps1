param([string]$InnoSetup='C:\Program Files\Inno Setup 7\ISCC.exe')
$ErrorActionPreference='Stop'
$dir=Join-Path $PSScriptRoot 'v194\build-input'
$iss=Join-Path $dir 'ModSetup.iss'
foreach($p in @($iss,(Join-Path $dir 'RRSNGViewerProxy.exe'),(Join-Path $dir 'payload\rrs-ng-mod\bin\viewer.exe'),(Join-Path $dir 'payload\rrs-ng-mod\bin\network.dll'),(Join-Path $PSScriptRoot 'rostov-addon\RostovPatch.exe'))){if(!(Test-Path -LiteralPath $p)){throw "Prepare matching runtime payload and helpers first: $p"}}
$proxy=(Get-FileHash -LiteralPath (Join-Path $dir 'RRSNGViewerProxy.exe')).Hash
$helper=(Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'rostov-addon\RostovPatch.exe')).Hash
if(!(Select-String -LiteralPath $iss -SimpleMatch "ProxySHA = '$proxy'")){throw 'Proxy SHA mismatch'}
if(!(Select-String -LiteralPath $iss -SimpleMatch "RostovHelperSHA = '$helper'")){throw 'Rostov helper SHA mismatch'}
& $InnoSetup $iss
if($LASTEXITCODE){throw 'Inno Setup failed'}
Get-ChildItem (Join-Path (Split-Path $dir -Parent) 'output') -Filter '*Setup.exe' |Get-FileHash -Algorithm SHA256