# Real bounded import contracts. Use a dedicated clean checkout matching the
# finished run's tested revision. No commits, publication or network pushes occur.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Checkout,[Parameter(Mandatory)][string]$RunDirectory,[Parameter(Mandatory)][string]$ArtifactDirectory)
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath($Checkout);$r=[IO.Path]::GetFullPath($ArtifactDirectory)
$run=[IO.DirectoryInfo]::new([IO.Path]::GetFullPath($RunDirectory))
$script=Join-Path $PSScriptRoot 'RemoteQualification.cs'
foreach($path in @($root,$run.FullName,(Split-Path $r -Parent))){if(-not(Test-Path -LiteralPath $path -PathType Container)){throw "Missing $path"}}
if(Test-Path -LiteralPath $r){throw 'Fresh contract artifacts required'}
$summary=Get-Content -LiteralPath (Join-Path $run.FullName 'summary.json') -Raw|ConvertFrom-Json
if($summary.phase -ne 'finished' -or $summary.snapshot_inventory -ne 'git_worktree_tracked_and_nonignored_untracked_v1'){throw 'A finished complete-inventory run is required'}
New-Item -ItemType Directory -Path $r|Out-Null
$prior=@{};foreach($name in @('TEMP','TMP')){$prior[$name]=[Environment]::GetEnvironmentVariable($name,'Process')}
$env:TEMP=$r;$env:TMP=$r;Push-Location -LiteralPath $root
try{
 $results=[Collections.Generic.List[object]]::new()
 foreach($mode in @('positive','missing-native','extra-path','unknown-mode','bad-metadata')){
  if(git status --porcelain){throw 'Import fixture is not clean'}
  $caseRun=$run.FullName
  if($mode -ne 'positive'){
   $caseRun=Join-Path $r ('negative-'+$mode);if(Test-Path -LiteralPath $caseRun){throw 'Fresh negative input required'};New-Item -ItemType Directory -Path $caseRun|Out-Null
   $j=Get-Content -LiteralPath (Join-Path $run.FullName 'summary.json') -Raw|ConvertFrom-Json
   if($mode -eq 'missing-native'){$j.source_hashes.PSObject.Properties.Remove('native/bsim330-host/Cargo.toml')}
   if($mode -eq 'extra-path'){$j.source_hashes|Add-Member -NotePropertyName '.git/config' -NotePropertyValue ('0'*64)}
   if($mode -eq 'unknown-mode'){$j.snapshot_inventory='unknown_inventory'}
   if($mode -eq 'bad-metadata'){$j.cargo_metadata_sha256='0'*64}
   $j|ConvertTo-Json -Depth 24|Set-Content -LiteralPath (Join-Path $caseRun 'summary.json')
   Copy-Item -LiteralPath (Join-Path $run.FullName 'cargo-metadata.json') -Destination $caseRun
  }
  & dotnet run --file $script --artifacts-path "$r/import-verified-host" -- --import-run $caseRun --label snapshot-smoke --no-publish *> "$r/import-$mode.log"
  $code=$LASTEXITCODE
  if(($mode -eq 'positive' -and $code -ne 0)-or($mode -ne 'positive' -and $code -eq 0)){throw "Unexpected import result $mode $code"}
  $results.Add(@{case=$mode;exit=$code;expected=if($mode -eq 'positive'){'accepted'}else{'refused'}})
  $export=Join-Path $root 'evidence/remote-runs'
  if(Test-Path -LiteralPath $export -PathType Container){
   $files=@(Get-ChildItem -LiteralPath $export -Recurse -File)
   if($files.Count){if($files.Count -ne 2 -or @($files|Where-Object Name -notin @('manifest.json','checksums.json')).Count){throw 'Unknown export files preserved'}
    $dest=Join-Path $r ('export-'+$mode);if(-not(Test-Path -LiteralPath $dest -PathType Container)){New-Item -ItemType Directory -Path $dest|Out-Null}
    foreach($file in $files){$full=[IO.Path]::GetFullPath($file.FullName);if(-not $full.StartsWith([IO.Path]::GetFullPath($export)+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Export path escape'};Copy-Item -LiteralPath $full -Destination $dest;$copy=Join-Path $dest $file.Name;if((Get-FileHash -LiteralPath $copy).Hash -ne (Get-FileHash -LiteralPath $full).Hash){throw 'Export copy mismatch'};Remove-Item -LiteralPath $full}
   }
  }
 }
 $results|ConvertTo-Json|Set-Content -LiteralPath "$r/import-contracts.json"
}finally{Pop-Location;foreach($name in @('TEMP','TMP')){[Environment]::SetEnvironmentVariable($name,$prior[$name],'Process')}}
