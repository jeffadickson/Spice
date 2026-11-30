# A tiny synthetic crate exercises the real supervisor without presenting its
# fixture counters as simulator, cargo-mutants or Stryker qualification evidence.
Describe 'Endurance generated-framework orchestration' {
    It 'archives framework categories then runs seeded batches in a clean source fixture' {
        $root=Split-Path $PSScriptRoot -Parent
        $artifact=$env:SPICE_SOAK_TEST_ROOT
        if(-not(Test-Path -LiteralPath $artifact -PathType Container)){throw 'Set SPICE_SOAK_TEST_ROOT on E:'}
        $fixture=Join-Path $artifact ('framework-supervisor-'+[guid]::NewGuid().ToString('N'))
        foreach($folder in @('src','tests','examples','compat','dotnet','scripts')){New-Item -ItemType Directory -Force (Join-Path $fixture $folder)|Out-Null}
        foreach($file in @('rust-toolchain.toml','global.json','dotnet-tools.json','Makefile','scripts/Endurance.cs','scripts/Run-Endurance.ps1','scripts/HostTools.ps1')){Copy-Item (Join-Path $root $file) (Join-Path $fixture $file)}
        $support=Join-Path $fixture 'dotnet/Simulator.CampaignSupport'
        if(-not(Test-Path -LiteralPath $support -PathType Container)){New-Item -ItemType Directory -Path $support|Out-Null}
        Get-ChildItem -LiteralPath (Join-Path $root 'dotnet/Simulator.CampaignSupport') -File|ForEach-Object {Copy-Item -LiteralPath $_.FullName -Destination $support}
        $priorGit=@{};Get-ChildItem Env:GIT_CONFIG_*|ForEach-Object {$priorGit[$_.Name]=$_.Value}
        try {
        $env:GIT_CONFIG_COUNT='1';$env:GIT_CONFIG_KEY_0='safe.directory';$env:GIT_CONFIG_VALUE_0=$fixture
        Set-Content (Join-Path $fixture 'Cargo.toml') "[package]`nname='supervisor-fixture'`nversion='0.1.0'`nedition='2021'`nunused_snapshot_warning=true`n[dependencies]`nwitness={path='native/witness'}`n[workspace]"
        Set-Content (Join-Path $fixture 'Cargo.lock') "version = 4`n[[package]]`nname = 'supervisor-fixture'`nversion = '0.1.0'"
                foreach($native in @('witness','leaf')){New-Item -ItemType Directory -Path (Join-Path $fixture "native/$native") -Force|Out-Null}
        Set-Content (Join-Path $fixture 'native/leaf/Cargo.toml') "[package]`nname='leaf'`nversion='0.1.0'`nedition='2021'`n[lib]`npath='lib.rs'`n[profile.dev]`nopt-level=1"
        Set-Content (Join-Path $fixture 'native/leaf/lib.rs') 'pub fn value()->u32{42}'
        Set-Content (Join-Path $fixture 'native/witness/Cargo.toml') "[package]`nname='witness'`nversion='0.1.0'`nedition='2021'`n[dependencies]`nleaf={path='../leaf'}`n[lib]`npath='lib.rs'"
        Set-Content (Join-Path $fixture 'native/witness/lib.rs') 'pub fn value()->u32{leaf::value()}'
        Set-Content (Join-Path $fixture 'src/lib.rs') 'pub fn value()->u32{witness::value()}'
        Set-Content (Join-Path $fixture 'build-input.txt') 'required'
        Set-Content (Join-Path $fixture 'build.rs') 'fn main(){assert_eq!(include_str!("build-input.txt").trim(),"required");}'
        New-Item -ItemType Directory -Path (Join-Path $fixture '.cargo')|Out-Null
        Set-Content (Join-Path $fixture '.cargo/config.toml') "[build]`njobs=1"
        Set-Content (Join-Path $fixture 'tests/endurance.rs') '#[test] #[ignore] fn seeded_batch(){ println!("ENDURANCE cases=1024 seed={}",std::env::var("SPICE_CAMPAIGN_SEED").unwrap()); }'
        Set-Content (Join-Path $fixture 'tests/property_campaign.rs') '#[test] fn synthetic_property_inventory(){assert_eq!(supervisor_fixture::value(),42);}'
        Set-Content (Join-Path $fixture '.gitignore') "/work/`n/target/"
        Set-Content (Join-Path $fixture 'scripts/Mutation.cs') 'System.IO.Directory.CreateDirectory("evidence");System.IO.File.WriteAllText("evidence/mutation.json","{\"killed\":0,\"total\":0}");'
        $stub=@'
#:property PublishAot=false
using System.Text.Json;
Directory.CreateDirectory("work");
var shard=args[Array.IndexOf(args,"--shard")+1];
object Tool(string version)=>new{version,status="completed",report_sha256=(string?)null,candidates=0,killed=0,survived=0,timed_out=0,invalid=0,not_covered=0,pending=0,other=0,ignored=0,unattempted=0};
var path=Path.GetFullPath("work/synthetic-framework.json");
File.WriteAllText(path,JsonSerializer.Serialize(new{status="completed",shard,cargo_mutants=Tool("27.1.0"),stryker=Tool("5.0.0")}));
Console.WriteLine("Framework summary: "+path);
'@
        Set-Content (Join-Path $fixture 'scripts/FrameworkMutations.cs') $stub
        & cargo generate-lockfile --manifest-path (Join-Path $fixture 'Cargo.toml') --offline *> $null
        if($LASTEXITCODE){throw 'Fixture lock generation failed'}
        & git init -b main $fixture *> $null
        & git -C $fixture add .
        & git -C $fixture -c user.name=Fixture -c user.email=fixture@localhost commit -m fixture *> $null
        Push-Location $fixture
        try{$output=& dotnet run --file scripts/Endurance.cs --artifacts-path (Join-Path $artifact ('supervisor-host-'+[guid]::NewGuid().ToString('N'))) -- --minutes 0.75 --seed 42 2>&1|Out-String;$code=$LASTEXITCODE}finally{Pop-Location}
        if($code -ne 0){throw $output}
        $marker=[regex]::Match($output,'(?m)^Campaign summary: (.+)\r?$')
        $path=$marker.Groups[1].Value.Trim()
        $report=Get-Content -Raw $path|ConvertFrom-Json
        $report.status|Should -Match '^budget_exhausted'
        $report.source_dirty|Should -Be $false
        $report.mutation_status|Should -Be 'skipped_explicitly'
        $report.framework_mutation_status|Should -Be 'completed'
        $report.framework_shard|Should -Be '10/16'
        @($report.framework_mutation_counts.PSObject.Properties).Count|Should -Be 20
        $report.framework_tool_versions.stryker|Should -Be '5.0.0'
        $report.cases|Should -BeGreaterThan 0
        $report.property_count|Should -Be 1
        $report.property_cases_per_method|Should -Be 128
        ($report.cases % 128)|Should -Be 0
        $report.case_count_kind|Should -Be 'completed_requested_property_cases_excludes_replay_and_shrinks'
        $native=Join-Path (Split-Path $path -Parent) 'framework-mutations.json'
        $report.framework_summary_sha256|Should -Be (Get-FileHash $native).Hash.ToLowerInvariant()
        (Get-Content -LiteralPath (Join-Path (Split-Path $path -Parent) 'cargo-metadata.log') -Raw)|Should -Match 'profiles for the non root package'
        $metadataPath=Join-Path (Split-Path $path -Parent) 'cargo-metadata.json'
        $report.cargo_metadata_sha256|Should -Be (Get-FileHash -LiteralPath $metadataPath).Hash.ToLowerInvariant()
        (Get-Content -LiteralPath $metadataPath -Raw)|ConvertFrom-Json|Should -Not -BeNullOrEmpty
        $report.snapshot_inventory|Should -Be 'git_worktree_tracked_and_nonignored_untracked_v1'
        foreach($required in @('native/witness/Cargo.toml','native/leaf/Cargo.toml','build.rs','build-input.txt','.cargo/config.toml')){
            $report.source_hashes.$required|Should -Not -BeNullOrEmpty
        }
        }finally{
            Get-ChildItem Env:GIT_CONFIG_*|ForEach-Object {Remove-Item -LiteralPath ('Env:'+ $_.Name)}
            foreach($entry in $priorGit.GetEnumerator()){Set-Item -LiteralPath ('Env:'+ $entry.Key) -Value $entry.Value}
        }
    }
}
