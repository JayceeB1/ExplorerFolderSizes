# Run in a local Windows session with Explorer available.
$ErrorActionPreference='Stop'
& "$PSScriptRoot\build.cmd" test
if($LASTEXITCODE){throw 'Build failed'}
$root=Join-Path ([IO.Path]::GetTempPath()) ("EFS-"+[guid]::NewGuid().ToString('N')+"\Sample")
foreach($dir in @('A empty','B documents','C photos\Nested','D.ext','E archives')){
    New-Item -ItemType Directory -Force -Path "$root\$dir" | Out-Null
}
[IO.File]::WriteAllBytes("$root\B documents\a.dat",[byte[]]::new(1536))
[IO.File]::WriteAllBytes("$root\C photos\Nested\a.dat",[byte[]]::new(3145728))
[IO.File]::WriteAllBytes("$root\File.txt",[byte[]]::new(123))
New-Item -ItemType Junction -Path "$root\E archives\Link" -Target "$root\C photos" | Out-Null
foreach($n in 1..300){New-Item -ItemType Directory -Path "$root\Middle $n" | Out-Null}
New-Item -ItemType Directory -Path "$root\Z last" | Out-Null
[IO.File]::WriteAllBytes("$root\Z last\large.dat",[byte[]]::new(5242880))
[IO.File]::WriteAllBytes("$root\Middle 1\one.dat",[byte[]]::new(1048576))
[IO.File]::WriteAllBytes("$root\Middle 2\two.dat",[byte[]]::new(1048577))
$shell=New-Object -ComObject Shell.Application
$shell.Open($root)
$w=$null
for($i=0;$i -lt 40 -and !$w;$i++){
    Start-Sleep -Milliseconds 200
    $w=$shell.Windows() | Where-Object { $_.LocationURL -and ([uri]$_.LocationURL).LocalPath -eq $root } | Select-Object -First 1
}
if(!$w){throw "Explorer window not found. Test data saved in $root"}
try {
    $w.Document.CurrentViewMode=4
    $w.Document.SortColumns='prop:System.ItemNameDisplay;'
    Start-Sleep -Milliseconds 700
    & "$PSScriptRoot\build\Test.exe" $w.hwnd $root
    if($LASTEXITCODE){throw "Test failed ($LASTEXITCODE)"}
} finally {
    if($w.LocationURL -and ([uri]$w.LocationURL).LocalPath -eq $root){$w.Quit()}
    Write-Output "Test data saved in $root"
}
