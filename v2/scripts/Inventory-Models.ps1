# ARCH-QUAL-006. Probe each distinct native card spelling through the same
# in-process elaborator as the CLI. Run in a fresh PowerShell 7.7 (.NET 11) process.
param([Parameter(Mandatory)][string]$SdkDirectory,[Parameter(Mandatory)][string]$Library,
      [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
foreach($dir in $SdkDirectory,$Output,"$root/cpp/parser"){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
if(!(Test-Path -LiteralPath $Library -PathType Leaf)){throw $Library}
if(Get-ChildItem -LiteralPath $Output -Force){throw 'Use a fresh output directory'}
$env:SPICE_V2_CAPI_LIB=(Resolve-Path -LiteralPath $Library).Path
$source="$root/cpp/parser/spice_parser.cpp"
$files=@($Library,$source,"$SdkDirectory/Spice.Ir.dll","$SdkDirectory/Spice.Sdk.dll")
Get-FileHash -LiteralPath $files|Export-Csv -LiteralPath "$Output/hashes.csv"
foreach($dll in $files[2..3]){Add-Type -LiteralPath $dll}
$text=Get-Content -LiteralPath $source -Raw
$start=$text.IndexOf('Diagnostic parse_model_directive(')
$end=$text.IndexOf('unsupported .MODEL type',$start)
if($start -lt 0 -or $end -lt $start){throw 'Review model dispatch boundaries'}
$blocks=[regex]::Split($text.Substring($start,$end-$start),'(?m)(?=^    if \(type_low == )')
if($blocks.Count -ne 18){throw "Unexpected dispatch count $($blocks.Count)"}
$backend=[Spice.Sdk.NativeCppBackend]::new($true)
try {
    $rows=foreach($block in $blocks[1..17]){
        $header=$block.Substring(0,$block.IndexOf('{'))
        $types=[regex]::Matches($header,'type_low == "(\w+)"')|ForEach-Object {$_.Groups[1].Value}
        $keys=@([regex]::Matches($block,'\b(?:k|flag|low_tok) == "([^"]+)"')|ForEach-Object {$_.Groups[1].Value})
        $mos='nmos' -in $types
        $levels=if($mos){1,2,3,49,54}else{0}
        foreach($level in $levels){
            $all=@($keys)
            # The typed table dispatches by suffix, outside the literal if-chain.
            if($mos -and $level -ge 49){
                $targets=[regex]::Matches($text,'\{"(\w+)", &MosfetSpec::\w+\}')
                if(!$targets.Count){throw 'Missing geometry binding table'}
                foreach($target in $targets){
                    foreach($axis in 'l','w','p'){$all+=$axis+$target.Groups[1].Value}
                }
            }
            $literals=@()
            if($mos){
                $family=if($level -lt 4){'L123'}else{'Bsim'}
                $allow=[regex]::Match($block,"k${family}Params\s*=\s*\{([^}]+)\}")
                if(!$allow.Success){throw $family}
                $literals=@([regex]::Matches($allow.Groups[1].Value,'"([^"]+)"')|ForEach-Object {$_.Groups[1].Value}|Sort-Object -Unique)
                $all+=$literals
                if($level -ge 49){
                    # Parser also accepts a single L/W/P prefix for multi-letter names.
                    foreach($prefix in 'l','w','p'){$all+=@($literals|Where-Object Length -gt 1|ForEach-Object {"$prefix$_"})}
                }
            }
            foreach($type in $types){
                $profile=if($mos){"$type-$level"}else{$type}
                $base=switch($type){
                    'osdi' {'lib=unloaded.osdi model=example'}
                    'cpl' {'len=1 l=2 c=2'}
                    'ltra' {'len=1'}
                    'txl' {'len=1'}
                    default {if($mos){"level=$level"}else{''}}
                }
                $template="Inventory probe`nV1 x 0 1`n.model probe $type ({0})`n.op`n.end`n"
                $baseline=$backend.InspectModels(($template -f $base))
                if(!$baseline.Elaborated -or $baseline.Cards.Length -ne 1){throw "$profile $($baseline.Diagnostic)"}
                foreach($key in ($all|Sort-Object -Unique)){
                    $value=switch($key){
                        'level' {if($mos){$level}else{1}}
                        'lib' {'unloaded.osdi'}
                        'model' {'example'}
                        'version' {'4.8.2'}
                        'tox' {'4n'}
                        'toxe' {'4n'}
                        'nch' {'1.7e17'}
                        'ndep' {'1.7e17'}
                        default {1}
                    }
                    $token=if($block.Contains("flag == `"$key`"") -or $key -in 'pchan','nchan'){$key}else{"$key=$value"}
                    $probe=$backend.InspectModels(($template -f "$base $token"))
                    $field=$probe.Cards[0].Parameters[-1]
                    if($field.Name -ne $key){throw "Skipped $profile $key"}
                    $status=if(!$probe.Elaborated){'rejected-value'}else{$field.Disposition}
                    $origin=if($key -in $literals){'literal'}elseif($key -in $keys){'dispatch'}else{'prefix'}
                    [pscustomobject]@{profile=$profile;name=$key;origin=$origin;token=$token;status=$status;diagnostic=$probe.Diagnostic}
                }
            }
        }
    }
    $rows|Export-Csv -LiteralPath "$Output/probes.csv"
    $rows|Group-Object profile,status|Select-Object Name,Count|Export-Csv -LiteralPath "$Output/summary.csv"
    $rows|Group-Object status|Select-Object Name,Count
} finally {$backend.Dispose()}
