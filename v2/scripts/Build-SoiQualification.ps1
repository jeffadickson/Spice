# Build optional qualification-only OSDI modules from a reviewed ngspice tree.
# Run from an x64 MSVC developer shell. No binary or third-party source is vendored.
param([Parameter(Mandatory)][string]$Source,[Parameter(Mandatory)][string]$Output,
      [ValidateSet("cl","clang-cl")][string]$Compiler="cl",
      [switch]$GenericLoad)
$ErrorActionPreference='Stop'
foreach($dir in $Source,$Output,"$Source/visualc/src/include","$Source/src/include","$PSScriptRoot/../cpp/osdi"){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
if((git -C $Source rev-parse HEAD) -ne 'e8285746c73a8229cf922487c8ccfcf6bea61bce'){throw 'Unexpected ngspice revision'}
$Source=(Resolve-Path -LiteralPath $Source).Path
$Output=(Resolve-Path -LiteralPath $Output).Path
# A pin is meaningful only for unchanged kernel and header inputs.
$inputs=@("src/include","visualc/src/include","src/spicelib/devices/bsim3soi_fd","src/spicelib/devices/bsim3soi_dd","src/spicelib/devices/bsim3soi_pd")
$changes=git -C $Source status --porcelain -- @inputs
if($LASTEXITCODE -or $changes){throw "Use an unmodified kernel and headers"}
# Clang lowers NaN classification and square root inline on x64. These
# kernels inspect returned values, never errno. Retain IEEE exceptional
# values and operation order, including separate multiply and add.
$cc=(Get-Command "$Compiler.exe" -CommandType Application -ErrorAction Stop).Source
$extra=@()
if($Compiler -eq "clang-cl"){
    $extra=@("/clang:-O3","/clang:-ffp-contract=off","/clang:-fno-math-errno")
}
$oldTemp=$env:TEMP
$oldTmp=$env:TMP
$env:TEMP=$env:TMP=$Output
Push-Location -LiteralPath $Output
try {
    foreach($family in 'fd','dd','pd'){
        $dir="$Source/src/spicelib/devices/bsim3soi_$family"
        if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
        $id="b3soi$family"
        $flags=@('/nologo','/std:c11','/O2','/MD','/D_CRT_SECURE_NO_WARNINGS','/DHAVE_CONFIG_H',"/I$Source/visualc/src/include","/I$Source/src/include","/I$dir","/I$PSScriptRoot/../cpp/osdi")
        # ARCH-QUAL-080. Keep the original entry for DC, AC, debug and
        # self-heating. The comparison build also uses it for ordinary loads.
        $dispatch=@(if(!$GenericLoad){'/DSPICE_SOI_ISOTHERMAL'})
        $objects=foreach($suffix in '','mpar','ld','set','temp','check','acld'){
            $file="$dir/$id$suffix.c"
            # Keep the pinned checkout immutable. Apply the equivalent DD
            # charge algebra only in the local build tree, failing on drift.
            if($id -eq 'b3soidd' -and $suffix -eq 'ld'){
                $sourceText=[IO.File]::ReadAllText($file)
                $expressions=@{
                    # Qe1 contains T5*Xc. In the transient Jacobian include
                    # the chain through the effective gate, body and channel
                    # voltages. Keep the reference AC matrix for AC replay.
                    'dQe1_dVe = dQbf0_dVe + T6 * (dVbs0_dVe - dVbsdio_dVe);'=@'
dQe1_dVe = dQbf0_dVe + T6 * (dVbs0_dVe - dVbsdio_dVe);
if (ckt->CKTmode & MODETRAN)
    dQe1_dVe += T5 * (dXc_dVc*dVcs_dVe + dXc_dVb*dVbseff_dVe + dXc_dVg*dVgsteff_dVe);
'@
                    'T5   = T1*VdsCV - T2;'='T5 = dd_partition(Vgsteff,K1,sqrtPhis,sqrtPhisd,VdsCV,CONST_2OV3);'
                    'T6   = T3*VcsCV - T4;'='T6 = dd_partition(Vgsteff,K1,sqrtPhis,sqrtPhisc,VcsCV,CONST_2OV3);'
                    'Nomi  = K1*(CONST_2OV3*T1*T0 - 0.4*T2 - T3);'='Nomi = dd_bulk_moment(Vgsteff,K1,sqrtPhis,sqrtPhisc,VcsCV,CONST_2OV3);'
                    'Denomi = T4*VdsCV - T5;'='Denomi = dd_partition(Vgsteff,K1,sqrtPhis,sqrtPhisd,VdsCV,CONST_2OV3);'
                }
                foreach($entry in $expressions.GetEnumerator()){
                    if($sourceText.IndexOf($entry.Key) -lt 0 -or $sourceText.IndexOf($entry.Key) -ne $sourceText.LastIndexOf($entry.Key)){
                        throw "Unexpected DD charge expression: $($entry.Key)"
                    }
                    $sourceText=$sourceText.Replace($entry.Key,$entry.Value)
                }
                $file=Join-Path $Output 'b3soiddld.generated.c'
                $helper=[IO.File]::ReadAllText("$PSScriptRoot/SoiCharge.h")
                [IO.File]::WriteAllText($file,$helper+"`n"+$sourceText)
            }
            if($suffix -eq 'ld'){
                # Only the checked local kernel copy is instrumented. Replay the
                # kernel's own zero-charge stamp without redoing its bias solve.
                $text=[IO.File]::ReadAllText($file)
                # ARCH-QUAL-076. Only shorten the two width exponentials
                # for the exact exp(+/-0) case. Keep the bias derivative,
                # threshold branch and nonzero libm call unchanged.
                $tag=$id.ToUpperInvariant()
                $width=[regex]("(?m)(T0 = -0\.5[^;`r`n]*pParam->${tag}dvt1w[^;`r`n]*;\s*if \(T0 > -EXPL?_THRESHOLD\)\s*\{\s*T1 = )exp\(T0\);")
                if($width.Matches($text).Count -ne 2){throw "Unexpected width terms in $file"}
                $text=$width.Replace($text,'${1}T0 == 0.0 ? 1.0 : exp(T0);')
                if($family -ne 'pd'){
                    $body=[regex]::Escape("T0 = -pParam->${tag}dvbd1 * pParam->${tag}leff / pParam->${tag}litl;")+
                          '\s*'+[regex]::Escape("T1 = pParam->${tag}dvbd0 * (exp(0.5*T0) + 2*exp(T0));")
                    if([regex]::Matches($text,$body).Count -ne 1){throw "Unexpected body factor in $file"}
                    $text="extern double spice_body_factor(void);`n"+[regex]::Replace($text,$body,'T1 = spice_body_factor();')
                }
                # FD and DD use a process-wide NaN diagnostic latch. Isolate
                # it per trial so one device cannot mask a later fatal error.
                if($family -ne "pd"){
                    $latch="static int nanfound = 0;"
                    if($text.IndexOf($latch) -lt 0 -or $text.IndexOf($latch) -ne $text.LastIndexOf($latch)){throw "Unexpected NaN guard in $file"}
                    $text=$text.Replace($latch,"int nanfound = 0;")
                }
                $anchor='}  /* End of Mosfet Instance */'
                if($text.IndexOf($anchor) -lt 0 -or $text.IndexOf($anchor) -ne $text.LastIndexOf($anchor) -or
                   !$text.Contains('line850:')){throw "Unexpected stamp layout in $file"}
                $file=Join-Path $Output ($id+'ld.generated.c')
                $hook="if (spice_capture_dynamic()) goto line850;`n     "
                [IO.File]::WriteAllText($file,"extern int spice_capture_dynamic(void);`n"+$text.Replace($anchor,$hook+$anchor))
            }
            if ($suffix -eq 'ld' -and !$GenericLoad) {
                # Specialize only the validated private single-instance call.
                # Keep the same equations, NaN checks and stamp capture hook.
                $fast=[IO.File]::ReadAllText($file)
                # ARCH-QUAL-086. The bridge binds exactly one model and one
                # instance. Retain loop scope and continue semantics, but no
                # list traversal or opaque calls across live bias derivatives.
                $suffixHeader='#include "ngspice/suffix.h"'
                $probe=[IO.File]::ReadAllText("$PSScriptRoot/SoiProbe.h").Replace('#pragma once','')
                $constants=@(
                    @("model = ${tag}nextModel(model)",'model = NULL',1),
                    @("here = ${tag}nextInstance(here)",'here = NULL',1),
                    @('NIintegrate(','soi_probe(',5),
                    @('T1 = spice_body_factor();','T1 = body_factor;',$(if($family -eq 'pd'){0}else{1})),
                    @("${tag}load(GENmodel *inModel, CKTcircuit *ckt)",'spice_isothermal_load(GENmodel *inModel, CKTcircuit *ckt, double body_factor)',1),
                    @("selfheat = (model->${tag}shMod == 1) && (here->${tag}rth0 != 0.0);",'selfheat = 0;',1),
                    @("here->${tag}debugMod",'(0)',$(if($family -eq 'pd'){4}else{28})),
                    @('ckt->CKTmode','(MODETRAN | MODEINITFLOAT)',@{fd=19;dd=20;pd=18}[$family]),
                    @('ckt->CKTbypass','(0)',1),
                    @('ckt->CKTag[0]','(1e12)',1),
                    @($suffixHeader,"$suffixHeader`n$probe",1)
                )
                foreach($rule in $constants) {
                    if ([regex]::Matches($fast,[regex]::Escape($rule[0])).Count -ne $rule[2]) {
                        throw "Unexpected $id transient kernel expression $($rule[0])"
                    }
                    $fast=$fast.Replace($rule[0],$rule[1])
                }
                $special="$id.isothermal.generated.c"
                [IO.File]::WriteAllText((Join-Path $Output $special),$fast)
                $specialObj="$id.isothermal.$Compiler.obj"
                & $cc @flags @extra /c "/Fo$specialObj" $special | Out-Host
                if($LASTEXITCODE){throw $special}
                $specialObj
            }
            # Never link cached MSVC objects into a Clang provider or vice versa.
            $obj="$id$suffix.$Compiler.obj"
            if($file.EndsWith('.generated.c') -or !(Test-Path -LiteralPath $obj) -or (Get-Item $file).LastWriteTimeUtc -gt (Get-Item $obj).LastWriteTimeUtc){
                & $cc @flags @extra /c "/Fo$obj" $file | Out-Host
                if($LASTEXITCODE){throw $file}
            }
            $obj
        }
        & $cc @flags @extra @dispatch "/D$($family.ToUpperInvariant())_KERNEL" /LD "$PSScriptRoot/SoiQualification.c" @objects /link "/OUT:$id.osdi"
        if($LASTEXITCODE){throw $id}
    }
}finally{
    Pop-Location
    $env:TEMP=$oldTemp
    $env:TMP=$oldTmp
}
