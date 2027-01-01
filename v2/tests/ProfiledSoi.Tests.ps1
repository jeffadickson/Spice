# ARCH-QUAL-082. Exercise the real Windows compiler and independent control DLLs.
Describe 'Profiled SOI qualification' -Skip:(!$env:SOI_TEST_SOURCE) {
    BeforeAll {
        foreach($dir in $env:SOI_TEST_ROOT,$env:SOI_TEST_SOURCE,$env:SOI_TEST_CORPUS){
            if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
        }
        if(!(Test-Path -LiteralPath $env:SOI_TEST_EXE -PathType Leaf)){throw 'Missing SOI charge tests'}
        $builder=Join-Path $PSScriptRoot '../scripts/Build-ProfiledSoi.ps1'
        $out=Join-Path $env:SOI_TEST_ROOT ("profile test "+[guid]::NewGuid().ToString('N'))
        if(Test-Path -LiteralPath $out){throw $out}
        New-Item -ItemType Directory -Path $out|Out-Null
        $options=@{Source=$env:SOI_TEST_SOURCE;Output=$out;Corpus=$env:SOI_TEST_CORPUS;ChargeTest=$env:SOI_TEST_EXE}
    }
    It 'rejects missing inputs before generating files' {
        foreach($key in 'Source','Corpus','ChargeTest','Output'){
            $invalid=$options.Clone()
            $invalid[$key]=Join-Path $out "missing-$key"
            { & $builder @invalid } | Should -Throw "*missing-$key*"
        }
        @(Get-ChildItem -LiteralPath $out -Force).Count | Should -Be 0
    }
    It 'isolates counters and preserves the DD control and caller environment' {
        $temp=$env:TEMP
        $tmp=$env:TMP
        $profile=$env:LLVM_PROFILE_FILE
        & $builder @options
        $env:TEMP | Should -BeExactly $temp
        $env:TMP | Should -BeExactly $tmp
        $env:LLVM_PROFILE_FILE | Should -BeExactly $profile
        @(Get-ChildItem -LiteralPath "$out/training" -Filter '*.profraw').Count | Should -Be 2
        foreach($f in 'fd','dd','pd'){
            $baseline=(Get-FileHash -LiteralPath "$out/control/b3soi$f.osdi").Hash
            $candidate=(Get-FileHash -LiteralPath "$out/provider/b3soi$f.osdi").Hash
            ($baseline -eq $candidate) | Should -Be ($f -eq 'dd')
        }
        @(Select-String -LiteralPath "$out/comparison.log" -Pattern 'matched 128 stamps').Count | Should -Be 12
        { & $builder @options } | Should -Throw '*empty output directory*'
    }
}
