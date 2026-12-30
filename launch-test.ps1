param([string]$script='test\probe.dsa',[string]$instance='TashaLab',[string]$extra='')
$ds='C:\Program Files\DAZ 3D\DAZStudio6\DAZStudio.exe'
$path=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot $script)).Path
$p=Start-Process -FilePath $ds -WorkingDirectory (Split-Path $ds) -ArgumentList "-instanceName $instance -copyAppSettings . -copySessionUI . -noDefaultScene -noPrompt $extra `"$path`"" -WindowStyle Hidden -PassThru
$p.Id
