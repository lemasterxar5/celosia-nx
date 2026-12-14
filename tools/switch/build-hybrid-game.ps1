[CmdletBinding()]
param(
    [string]$CMake='cmake.exe',
    [string]$BuildDirectory,
    [switch]$PackageOnly,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string]$DevkitPro='C:/devkitPro',
    [ValidateRange(1,8)][int]$Jobs=4
)
$ErrorActionPreference='Stop'
$sourceRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
# v228: renut_nx_ultimate_base's patched uam (tools-ext/uam-renut: its PATCHES.md; built from its app/thirdparty/uam):
# fixes stock uam's Maxwell scheduling (patch 7 no dual issue, patch 8 stall 2 before a new block: both made 4 x 8-pixel
# specks) and adds packed halves (patch 15, dk_h2op) for FSR 1's EASU. Without it: devkitPro's uam and no EASU.
$Uam=[IO.Path]::GetFullPath((Join-Path $sourceRoot '../tools-ext/uam-renut/uam.exe'))
$UamPatched=Test-Path -LiteralPath $Uam
if(!$UamPatched){$Uam="$DevkitPro/tools/bin/uam.exe";Write-Warning 'renut uam missing: stock uam, no FSR 1 EASU'}
if(!$BuildDirectory){$BuildDirectory=Join-Path ([IO.Path]::GetFullPath((Join-Path $sourceRoot '../..'))) 'hybrid-runtime-arm'}
$BuildDirectory=(Resolve-Path -LiteralPath $BuildDirectory).Path
if((Get-Content -LiteralPath (Join-Path $BuildDirectory 'CMakeCache.txt') -Raw) -match 'CELOSIA_HYBRID_RELOCATION_AUDIT:BOOL=ON') {
    throw 'Audit-only ELF cannot be packaged as a game NRO'
}
$OutputDirectory=[IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$priorDevkitPro=$env:DEVKITPRO
try {
    $env:DEVKITPRO=$DevkitPro
    if(!$PackageOnly) {
        & $CMake --build $BuildDirectory --target celosia_switch_game -j $Jobs *> (Join-Path $OutputDirectory 'build.log')
        if($LASTEXITCODE){Get-Content (Join-Path $OutputDirectory 'build.log') -Tail 16;throw 'Switch game build failed'}
    }
} finally {$env:DEVKITPRO=$priorDevkitPro}
$shaderDir=Join-Path $OutputDirectory 'romfs/shaders'
New-Item -ItemType Directory -Force -Path $shaderDir | Out-Null
$backend=Join-Path $sourceRoot 'PS2Recomp/ps2xRuntime/src/lib/native/deko3d'
foreach($family in @('native','shadow')){foreach($stage in @('vert','frag')){
    & $Uam -s $stage -o (Join-Path $shaderDir "celosia_$family.$stage.dksh") (Join-Path $backend "$family.$stage.glsl")
    if($LASTEXITCODE){throw "Switch shader compilation failed: $family.$stage"}
}
}
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_opaque.frag.dksh') (Join-Path $backend 'opaque.frag.glsl')
if($LASTEXITCODE){throw 'Switch opaque shader compilation failed'}
# Lean variants (v105/v116): bit 0 alpha test, 1 background fade, 2 mips, 3 zero-add discard, 4 early tests,
# 5 near cull, 6 untextured, 7 opaque (no discards).
$lean=Get-Content -LiteralPath (Join-Path $backend 'lean.frag.glsl')
if($lean[0] -notmatch '^#version'){throw 'lean.frag.glsl must start with #version'}
$leanNames=@('LEAN_ALPHA','LEAN_BGFOG','LEAN_MIP','LEAN_ZEROADD','LEAN_EARLY','LEAN_NEARCULL','LEAN_UNTEXTURED','LEAN_OPAQUE')
for($v=0;$v -lt 256;++$v){
    $defines=@();for($b=0;$b -lt 8;++$b){if($v -band (1 -shl $b)){$defines+="#define $($leanNames[$b]) 1"}}
    $variantSource=Join-Path $shaderDir ('lean{0:D3}.frag.glsl' -f $v)
    Set-Content -LiteralPath $variantSource -Encoding ascii -Value (@($lean[0])+$defines+$lean[1..($lean.Count-1)])
    & $Uam -s frag -o (Join-Path $shaderDir ('celosia_lean{0:D3}.frag.dksh' -f $v)) $variantSource
    if($LASTEXITCODE){throw "Switch lean shader variant $v compilation failed"}
    Remove-Item -LiteralPath $variantSource
}
Remove-Item -LiteralPath (Join-Path $shaderDir 'celosia_lean.frag.dksh') -ErrorAction SilentlyContinue
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_depth.frag.dksh') (Join-Path $backend 'depth.frag.glsl')
if($LASTEXITCODE){throw 'Switch depth pre-pass shader compilation failed'}
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_sky.frag.dksh') (Join-Path $backend 'sky.frag.glsl')
if($LASTEXITCODE){throw 'Switch background image shader compilation failed'}
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_post.frag.dksh') (Join-Path $backend 'post.frag.glsl')
if($LASTEXITCODE){throw 'Switch post-process shader compilation failed'}
# v226: FSR 1 (EASU) as its own build of post.frag (POST_FSR), used only while the picture is enlarged with it.
$postFsrSource=Join-Path $shaderDir 'postfsr.frag.glsl'
$postLines=Get-Content -LiteralPath (Join-Path $backend 'post.frag.glsl')
if($postLines[0] -notmatch '^#version'){throw 'post.frag.glsl must start with #version'}
Set-Content -LiteralPath $postFsrSource -Encoding ascii -Value (@($postLines[0],'#define POST_FSR 1')+$postLines[1..($postLines.Count-1)])
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_postfsr.frag.dksh') $postFsrSource
if($LASTEXITCODE){throw 'Switch FSR 1 shader compilation failed'}
Remove-Item -LiteralPath $postFsrSource
# v228: renut's EASU (packed halves: the patched uam only)
if($UamPatched){
    & $Uam -s frag -o (Join-Path $shaderDir 'celosia_fsr_easu.frag.dksh') (Join-Path $backend 'fsr_easu.frag.glsl')
    if($LASTEXITCODE){throw 'Switch FSR 1 EASU shader compilation failed'}
}
# v160: the post as a compute pass, and the hard shadow resolve's trivial fragment.
& $Uam -s comp -o (Join-Path $shaderDir 'celosia_post.comp.dksh') (Join-Path $backend 'post.comp.glsl')
if($LASTEXITCODE){throw 'Switch compute post shader compilation failed'}
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_solid.frag.dksh') (Join-Path $backend 'solid.frag.glsl')
if($LASTEXITCODE){throw 'Switch solid resolve shader compilation failed'}
# v162: the mask passes' early-test fragment.
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_one.frag.dksh') (Join-Path $backend 'one.frag.glsl')
if($LASTEXITCODE){throw 'Switch mask shader compilation failed'}
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_shadowsoft.frag.dksh') (Join-Path $backend 'shadowsoft.frag.glsl')
if($LASTEXITCODE){throw 'Switch soft shadow shader compilation failed'}
# v163: the bloom chain / composite shaders.
foreach($b in 'bloomchain','bloomcomp','postfx','postplain','crt'){
    & $Uam -s frag -o (Join-Path $shaderDir "celosia_$b.frag.dksh") (Join-Path $backend "$b.frag.glsl")
    if($LASTEXITCODE){throw "Switch $b shader compilation failed"}
}
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_bloom.frag.dksh') (Join-Path $backend 'bloom.frag.glsl')
if($LASTEXITCODE){throw 'Switch bloom shader compilation failed'}
# v177: the screen blur, depth of field and glow passes.
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_effects.frag.dksh') (Join-Path $backend 'effects.frag.glsl')
if($LASTEXITCODE){throw 'Switch effects shader compilation failed'}
# v194: SMAA 1x's three passes (smaa.frag.glsl with smaa/SMAA.hlsl, read as Latin-1, put in place of its marker line).
$smaaTemplate=Get-Content -LiteralPath (Join-Path $backend 'smaa.frag.glsl')
if($smaaTemplate[0] -notmatch '^#version'){throw 'smaa.frag.glsl must start with #version'}
$smaaLibrary=[IO.File]::ReadAllText((Join-Path $backend 'smaa/SMAA.hlsl'),[Text.Encoding]::GetEncoding(28591))
for($p=0;$p -lt 3;++$p){
    $body=$smaaTemplate[1..($smaaTemplate.Count-1)]|ForEach-Object{if($_ -eq '//@SMAA_HLSL@'){$smaaLibrary}else{$_}}
    $variantSource=Join-Path $shaderDir "smaa$p.frag.glsl"
    Set-Content -LiteralPath $variantSource -Encoding ascii -Value (@($smaaTemplate[0],"#define SMAA_PASS $p")+$body)
    & $Uam -s frag -o (Join-Path $shaderDir "celosia_smaa$p.frag.dksh") $variantSource
    if($LASTEXITCODE){throw "Switch SMAA shader $p compilation failed"}
    Remove-Item -LiteralPath $variantSource
}
# Early-depth-test variant of the generic shader, generated from the same source.
$earlySource=Join-Path $shaderDir 'native_early.frag.glsl'
$generic=Get-Content -LiteralPath (Join-Path $backend 'native.frag.glsl')
if($generic[0] -notmatch '^#version'){throw 'native.frag.glsl must start with #version'}
Set-Content -LiteralPath $earlySource -Encoding ascii -Value (@($generic[0],'layout(early_fragment_tests) in;')+$generic[1..($generic.Count-1)])
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_native_early.frag.dksh') $earlySource
if($LASTEXITCODE){throw 'Switch early-test shader compilation failed'}
Remove-Item -LiteralPath $earlySource
# v191: the RTX-like lighting, plain and with the depth multisampled (DEPTH_MS).
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_light.frag.dksh') (Join-Path $backend 'light.frag.glsl')
if($LASTEXITCODE){throw 'Switch lighting shader compilation failed'}
$lightMsSource=Join-Path $shaderDir 'light_ms.frag.glsl'
$light=Get-Content -LiteralPath (Join-Path $backend 'light.frag.glsl')
if($light[0] -notmatch '^#version'){throw 'light.frag.glsl must start with #version'}
Set-Content -LiteralPath $lightMsSource -Encoding ascii -Value (@($light[0],'#define DEPTH_MS 1')+$light[1..($light.Count-1)])
& $Uam -s frag -o (Join-Path $shaderDir 'celosia_light_ms.frag.dksh') $lightMsSource
if($LASTEXITCODE){throw 'Switch multisampled lighting shader compilation failed'}
Remove-Item -LiteralPath $lightMsSource
# v216: one build per pass (LIGHT_MODE): 30 occlusion / bounce / reflection, 31 apply, 32 blur, 34 half-size depth
# plain; 33 (the depth copy) plain and multisampled.
# v220: 30f = mode 30 with the occlusion's taps on the full-size depth (before v220; CELOSIA_DIAG_AO_FULL220=1).
# v221: 30g = mode 30 as v220 (CELOSIA_DIAG_FULL_COLOUR221=1).
foreach($lm in @('30','31','32','33','34','33ms','30f','30g')){
    $lmSource=Join-Path $shaderDir ("light_m$lm.frag.glsl")
    $lmDefines=@("#define LIGHT_MODE $($lm.Substring(0,2))");if($lm -eq '33ms'){$lmDefines+='#define DEPTH_MS 1'};if($lm -eq '30f'){$lmDefines+='#define AO_FULL_DEPTH 1'};if($lm -eq '30g'){$lmDefines+='#define FULL_COLOUR 1'}
    Set-Content -LiteralPath $lmSource -Encoding ascii -Value (@($light[0])+$lmDefines+$light[1..($light.Count-1)])
    & $Uam -s frag -o (Join-Path $shaderDir "celosia_light_m$lm.frag.dksh") $lmSource
    if($LASTEXITCODE){throw "Switch lighting pass shader $lm compilation failed"}
    Remove-Item -LiteralPath $lmSource
}
$elf=Join-Path $OutputDirectory 'celosia_nx.elf'
Copy-Item -LiteralPath (Join-Path $BuildDirectory 'celosia_switch_game.elf') -Destination $elf
$nacp=Join-Path $OutputDirectory 'control.nacp'
& "$DevkitPro/tools/bin/nacptool.exe" --create 'Shadow of the Colossus' 'lemasterxar5' '0.5.0' $nacp
if($LASTEXITCODE){throw 'Switch NACP generation failed'}
$nro=Join-Path $OutputDirectory 'celosia_nx.nro'
& "$DevkitPro/tools/bin/elf2nro.exe" $elf $nro "--nacp=$nacp" "--icon=$(Join-Path $PSScriptRoot 'icon/icon.jpg')" "--romfsdir=$(Join-Path $OutputDirectory 'romfs')"
if($LASTEXITCODE){throw 'Switch NRO packaging failed'}
Get-FileHash -LiteralPath $nro -Algorithm SHA256
