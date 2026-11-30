# Tests the supervisor snapshot boundary independently of numerical/Intel gates.
# Every build, test result and synthetic fixture stays in this unique artifact run.
[CmdletBinding()]
param([string]$ArtifactDirectory,[switch]$UnitOnly)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
if(-not(Test-Path -LiteralPath $root -PathType Container)){throw 'Missing repository'}
if(-not $ArtifactDirectory){
    $parent=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}elseif($IsWindows){'E:/Artifacts'}else{[IO.Path]::GetTempPath()}
    if(-not(Test-Path -LiteralPath $parent -PathType Container)){throw 'Missing artifact root'}
    $ArtifactDirectory=Join-Path $parent ('Spice-snapshot-tests-'+[DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8))
}
$ArtifactDirectory=[IO.Path]::GetFullPath($ArtifactDirectory)
if(-not(Test-Path -LiteralPath (Split-Path $ArtifactDirectory -Parent) -PathType Container)){throw 'Missing artifact parent'}
if(Test-Path -LiteralPath $ArtifactDirectory){throw 'Fresh artifact directory required'}
New-Item -ItemType Directory -Path $ArtifactDirectory|Out-Null
$names=@('TEMP','TMP','SPICE_SNAPSHOT_TEST_ROOT','SPICE_SOAK_TEST_ROOT');$prior=@{}
foreach($name in $names){$prior[$name]=[Environment]::GetEnvironmentVariable($name,'Process');[Environment]::SetEnvironmentVariable($name,$ArtifactDirectory,'Process')}
Push-Location -LiteralPath $root
try{
    dotnet test (Join-Path $root 'dotnet/Simulator.CampaignSupport.Tests/Simulator.CampaignSupport.Tests.csproj') --artifacts-path (Join-Path $ArtifactDirectory 'managed') --collect 'XPlat Code Coverage' --results-directory (Join-Path $ArtifactDirectory 'coverage')
    if($LASTEXITCODE){throw 'Snapshot unit/property tests failed'}
    if(-not $UnitOnly){
        Import-Module Pester -MinimumVersion 5.0
        $config=New-PesterConfiguration;$config.Run.Path=@((Join-Path $root 'tests/Endurance.Tests.ps1'),(Join-Path $root 'tests/EnduranceFramework.Tests.ps1'));$config.Run.PassThru=$true
        $result=Invoke-Pester -Configuration $config
        [pscustomobject]@{passed=$result.PassedCount;failed=$result.FailedCount;skipped=$result.SkippedCount}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $ArtifactDirectory 'pester-summary.json')
        if($result.FailedCount){throw 'Snapshot supervisor integration tests failed'}
    }
}finally{Pop-Location;foreach($name in $names){[Environment]::SetEnvironmentVariable($name,$prior[$name],'Process')}}
