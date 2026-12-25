# ROM-free Windows release of Mega Man 2 (cycle backend, all preloaded mods). No publishing.
param([string]$Rom, [string]$BuildDir='build_release', [string]$EngineRoot, [string]$RecompUi, [switch]$SkipBuild)
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
if (-not $EngineRoot) { $EngineRoot=Join-Path $root 'nesrecomp' }
if (-not $RecompUi) { $RecompUi=Join-Path $root 'recomp-ui' }
if (-not $Rom) {
    $images=@(Get-ChildItem -LiteralPath $root -File | Where-Object { $_.Extension -ieq '.nes' })
    if ($images.Count -eq 1) { $Rom=$images[0].FullName }
}
& (Join-Path $EngineRoot 'tools/package_cycle_windows.ps1') -ProjectRoot $root -Target 'MegaMan2Recomp' -Title 'Mega Man 2' -BuildDir $BuildDir -Rom $Rom -EngineRoot $EngineRoot -RecompUi $RecompUi -SkipBuild:$SkipBuild -GameNotes 'Alt+Enter: fullscreen. Controller L/R: previous/next acquired weapon or item. Both stick clicks: system menu (Escape also works). Start: personal inventory. Co-op is off by default; enable the separate Co-op mod, which automatically enables Proto Man, and assign each device in Controls. Choose two or three local players (online play has two) and each character. Choose a shared screen, split screen or your own online view. Hold Select for 1.5 seconds to leave, then release and press again to return safely. Mods: Quick weapon switching (on), Adaptive Fit Widescreen (on), Proto Man and Bass (off; choose a solo starting character and swap with Select; credited graphics included, no MM4 requirement), Slide and Charge Shot (need your Mega Man 4 ROM), Reduce Slowdown (on), No Sprite Flicker (on), Replay capture (on). Proto Man sprite ripping/edits: Mister Man, The Spriters Resource (https://www.spriters-resource.com/wii/mm9/asset/68438/); Bass sprite ripping: Random Talking Bush, The Spriters Resource; original graphics: Capcom.'
