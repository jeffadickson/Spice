# What a model card actually contributes

[Search the native parameter index](model-index.md) · ARCH-QUAL-006 and ARCH-QUAL-014

## Inspect a deck

Run `spice_v2_cli inventory <deck.cir> [--dialect name] [--json report.json]`.
Omit the output option for stdout. The C entry point is `spice_model_inventory`.
Release any returned report with `spice_model_inventory_destroy`, including
on failure. The .NET SDK exposes `NativeCppBackend.InspectModels` for deck text
and for a SimulationRequestIr emitted from a schematic.

In `spice.models/1`, follow each scenario binding's zero-based card index
into the report-wide cards array. This identifies which bin was selected.
Match the instance ID to the element in that scenario. Card tokens reflect
elaboration including AKO inheritance. An ignored field was explicitly
skipped. A parsed field passed a handler, which may only validate or store it.
Metadata such as a version token does not identify a verified implementation.
On rejection inspect the diagnostic (CLI exit 3). Earlier tokens may be
unconfirmed and there are no usable scenario bindings.

The effective object shows native scalar storage after elaboration, including
defaults and potentially inactive values. It omits vectors, waveforms and
expression trees. The base and explicit ALTER scenarios do not enumerate
step or Monte Carlo samples. Inspection does not load external OSDI modules
or qualify their versions. Native BSIM DC is reduced. Check the reported
AC/transient charge mode for explicit CAPMOD 0, an omitted-mode approximation,
unsupported higher modes or disabled intrinsic charge. Inspection leaves
existing simulation acceptance rules unchanged.

## Native catalog snapshot · 2026-12-12

The probe extracts named branches, flags and literal lists from 17 parser
dispatch blocks. It exercises 45 type spellings across 53 profiles including
five canonical levels per MOS polarity. Numeric level aliases are not tested
separately. These are single-value probes of 2,154 distinct parameter names.
They do not enumerate combinations, arbitrary provider parameters or all
values of each selector.

| Parameter/profile probes | Parsed | Ignored | Metadata | Rejected at tested value | Total |
|---|---:|---:|---:|---:|---:|
| Literal candidates | 1,862 | 2,697 | 4 | 334 | 4,897 |
| Generated L/W/P candidates | 0 | 4,996 | 0 | 0 | 4,996 |
| Combined | 1,862 | 7,693 | 4 | 334 | 9,893 |

Of 435 literal BSIM fallback names, earlier handlers parse 57 at level 49
and 61 at level 54. Respectively 369 and 367 are ignored, one is metadata
and 8 and 6 reject the chosen value. The index includes additional direct
fields and generated candidates. These totals cannot be read as percentages
of real-world decks or physical model coverage.

## Electrical response

The solver sweep varied one control at a time on an NMOS at (Vd,Vg) of
(0.05,0.5) and (1,0.9) V with a body bias of −0.3 V. Gate and body AC
excitations were 1 and 0.25 V at 1 MHz. For each bias compare the four
signed terminal supply currents at DC and their real and imaginary AC
components. A response requires at least one absolute change exceeding
1e−16 A + 1e−9 times the absolute baseline component. The script fixes
geometry and mode controls and records the perturbations.

| Profile | Controls tested | Responded at both biases | Silent at both |
|---|---:|---:|---:|
| NMOS level 49 | 113 | 106 | 7 |
| NMOS level 54 | 118 | 111 | 7 |

ETA, GAMMA, KAPPA, KP, LAMBDA, THETA and VMAX map to legacy MOS fields.
Neither reduced BSIM path showed a response to those inputs. Prioritize
diagnostics for these assignments and geometry scaling. An observed change
establishes sensitivity only. Independent ngspice comparisons, transient
effects, PMOS sweeps and other families remain outside this measurement.

## Reproduce

In a fresh PowerShell 7.7 process from V2, set $sdk to the built .NET 11
SDK assembly directory, $lib to the matching C API library and $out to
a new empty directory under the artifact root. The scripts verify inputs
and preserve hashes, probes, summaries and sensitivity rows there.

```powershell
$ErrorActionPreference = 'Stop'
foreach ($dir in './scripts', $sdk, $out) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
if (!(Test-Path -LiteralPath $lib -PathType Leaf)) { throw $lib }
$env:TEMP = $env:TMP = $out
./scripts/Update-InventoryFields.ps1 -Check
./scripts/Inventory-Models.ps1 -SdkDirectory $sdk -Library $lib -Output $out
./scripts/Measure-ModelSensitivity.ps1 -SdkDirectory $sdk -Library $lib -Inventory $out
./scripts/Publish-ModelIndex.ps1 -Inventory $out -Check
```

Run the respective generator without -Check to refresh a reviewed snapshot.
The Windows release C API SHA256 was
`4659748995A6C53CA80F6E2AF5AC158F2A4946F842C45D56E42D3D21E000350D`.
The parser source SHA256 was
`2EED7D449AE0B3DD5963A99C104A457988BEB58C7ADA500A8E65ADC16B0172EF`.

Qualification included 19/19 CTests and 143/143 managed tests on rerun
after an HTTP port collision. Managed coverage was 18,858/21,574 lines and
5,953/8,776 branches. Targeted LLVM CLI coverage of model_inventory.cpp
was 42/123 lines and 20/64 branches. Native ABI coverage was unmeasured.
The existing malformed-input run used seed 0x5eed2026 for 4,500 cases.
It did not specifically fuzz the new inventory API. The CLI regression
detected one deliberate mutation suppressing ignored-field detection.
