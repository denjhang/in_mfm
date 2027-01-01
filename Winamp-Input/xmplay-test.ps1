param([Parameter(Mandatory=$true)][string]$PlayerDir,[switch]$Controls,[switch]$Installed)
$ErrorActionPreference='Stop'
if ($Controls) { . "$PSScriptRoot\controls.ps1" }
$root=Join-Path $PSScriptRoot ('build\xmp-'+[guid]::NewGuid().ToString('N'))
$null=New-Item -ItemType Directory -Path "$root\Plugins" -Force
Copy-Item -LiteralPath "$PlayerDir\xmplay.exe" -Destination $root
$dll=if ($Installed) { "$PlayerDir\Plugins\in_mfm.dll" } else { "$PSScriptRoot\build\in_mfm.dll" }
Copy-Item -LiteralPath $dll -Destination "$root\Plugins"
$config=[IO.Path]::ChangeExtension($dll,'.ini')
if (Test-Path -LiteralPath $config) { Copy-Item -LiteralPath $config -Destination "$root\Plugins" }
Write-Output (Get-FileHash -LiteralPath "$root\Plugins\in_mfm.dll").Hash
@'
[XMPlay]
MultiInstance=1
Volume=0
UpdateCheck=0
Loop=0
LoopList=0
AutoAdvance=1
AutoSave=0
NoPreload=1
UnloadLast=1
InTray=1
SeekStep=1
'@ | Set-Content -LiteralPath "$root\xmplay.ini" -Encoding ASCII
# Single-tone fixture derived from C-Player/test_api.c
[byte[]]$note=109,102,109,112,0,0,0,42,1,0,0,1,0,8,110,111,116,101,0,2,0,1,
    116,114,97,99,0,0,0,20,0,255,209,1,0,255,210,19,0,39,8,240,1,63,32,0,8,255,177,0
$name='probe-'+[char]0x6d4b+[char]0x8bd5+'.mfm'
if ($Controls) {
    $note[46]=250
    # In this disposable profile only, map Stop (0x51) to End without a modifier.
    'Shortcuts=50000000500019025100000023004F035200000027004D035300000025004B03' |
        Add-Content -LiteralPath "$root\xmplay.ini" -Encoding ASCII
}
[IO.File]::WriteAllBytes("$root\$name",$note)
$si=New-Object Diagnostics.ProcessStartInfo
$si.FileName="$root\xmplay.exe"
$si.WorkingDirectory=$root
$si.Arguments='-tray -closetrack "'+$root+'\'+$name+'"'
if ($Controls) { $si.Arguments=$si.Arguments.Replace('-closetrack','') }
$si.UseShellExecute=$false
$si.WindowStyle='Hidden'
$si.RedirectStandardError=$true
$si.EnvironmentVariables['IN_MFM_TEST_PIPE']='1'
$si.EnvironmentVariables['APPDATA']=$root
$si.EnvironmentVariables['LOCALAPPDATA']=$root
Write-Output $root
$watch=[Diagnostics.Stopwatch]::StartNew()
$proc=[Diagnostics.Process]::Start($si)
try {
    if ($Controls) { Invoke-PlaybackControls $proc }
    else { $read=$proc.StandardError.ReadToEndAsync() }
    if (!$proc.WaitForExit(12000)) {
        $proc.Refresh()
        Write-Output "timeout pid=$($proc.Id) title=$($proc.MainWindowTitle)"
        $proc.Modules | Where-Object ModuleName -Like 'in_*' | Select-Object FileName
        $null=$proc.CloseMainWindow()
        if (!$proc.WaitForExit(2000)) { $proc.Kill(); $proc.WaitForExit() }
    }
    if (!$Controls) { $log=$read.Result }
    $elapsed=$watch.ElapsedMilliseconds
    Write-Output "exit=$($proc.ExitCode) duration=$elapsed ms"
    Write-Output $log
    if ($Controls) {
        if ($proc.ExitCode -ne 0) {
            throw 'XMPlay control test failed'
        }
        return
    }
    if ($proc.ExitCode -ne 0 -or $log -notmatch 'play 132224\b' -or
        $log -notmatch 'eof 132224\b' -or $log -notmatch 'writes 230\b' -or
        $log -notmatch 'nonzero 1' -or $log -notmatch 'stop 1' -or $elapsed -lt 2000) {
        throw 'XMPlay playback test failed'
    }
    $list=Get-Content -LiteralPath "$root\xmplay.pls" -Encoding UTF8
    if ($list -notcontains ('title1='+[IO.Path]::GetFileNameWithoutExtension($name)) -or
        $list -notcontains 'length1=2.998') { throw 'Unexpected playlist metadata' }
    $list | Where-Object { $_ -match '^(title1|length1)=' }
} finally {
    if (!$proc.HasExited -and !$proc.WaitForExit(2500)) { $proc.Kill(); $proc.WaitForExit() }
    $proc.Dispose()
}
