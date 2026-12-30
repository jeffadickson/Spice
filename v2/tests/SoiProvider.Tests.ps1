# ARCH-QUAL-071. Opt-in integration with real compilers and unmodified
# upstream sources. Keep the test isolated from live benchmark modules.
Describe 'SOI qualification compiler selection' -Skip:(!$env:SOI_TEST_SOURCE) {
    BeforeAll {
        foreach($dir in $env:SOI_TEST_ROOT,$env:SOI_TEST_SOURCE,$env:SOI_TEST_CORPUS){
            if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
        }
        if(!(Test-Path -LiteralPath $env:SOI_TEST_EXE -PathType Leaf)){throw 'Missing SOI charge tests'}
        $builder=Join-Path $PSScriptRoot '../scripts/Build-SoiQualification.ps1'
        $out=Join-Path $env:SOI_TEST_ROOT ("provider-"+[guid]::NewGuid().ToString('N'))
        if(Test-Path -LiteralPath $out){throw $out}
        New-Item -ItemType Directory -Path $out|Out-Null
        $options=@{Source=$env:SOI_TEST_SOURCE;Output=$out}
    }
    It 'rejects unsupported compiler names before generating any inputs' {
        { & $builder @options -Compiler 'invalid' } | Should -Throw -ExceptionType ([Management.Automation.ParameterBindingException])
        @(Get-ChildItem -LiteralPath $out).Count | Should -Be 0
    }
    It 'builds and checks both providers without consuming foreign objects' {
        $originalTemp=$env:TEMP
        foreach($compiler in 'cl','clang-cl'){
            if($compiler -eq 'cl'){ & $builder @options }
            else { & $builder @options -Compiler $compiler }
            $env:TEMP | Should -BeExactly $originalTemp
            foreach($family in 'fd','dd','pd'){
                @(Get-ChildItem -LiteralPath $out -Filter "b3soi$family*.$compiler.obj").Count | Should -Be 7
            }
            & $env:SOI_TEST_EXE $out $env:SOI_TEST_CORPUS *> "$out/$compiler.log"
            $LASTEXITCODE | Should -Be 0
        }
    }
}
