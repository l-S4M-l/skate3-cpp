param(
    [ValidateSet('Map','Features','Deck')][string]$Mode='Map',
    [string]$Map,
    [Alias('Profile')][string]$BoardProfile,
    [uint64]$Frames=0,
    [string]$MissionInspect,
    [string]$MissionBundle,
    [switch]$Validation,
    [switch]$PhysicalSkater,
    [ValidateSet(0,1,2,4,8)][int]$Msaa=0
)
# VIEW_MAP.cmd / VIEW_SKATER.cmd. The game data comes from your prepared "skate 3 files" (SETUP.cmd, research/DEV_SETUP.md):
# University streams from the retail world .big (the viewer uses only the map's name), and the deck viewer builds its board,
# skater and camera profiles itself from your db.big / miscload.big (profile "retail").
$ErrorActionPreference='Stop'
$projectRoot=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$buildRoot=Join-Path $projectRoot 'build/game'
if(-not(Test-Path -LiteralPath $buildRoot)){$buildRoot=Join-Path $projectRoot 'build-vulkan-debug'} # an older checkout's build
$exe=switch($Mode){
    'Features'{Join-Path $buildRoot 'tools/feature_viewer/Release/skate3_feature_viewer.exe'}
    'Deck'{Join-Path $buildRoot 'tools/deck_viewer/Release/skate3_deck_viewer.exe'}
    default{Join-Path $buildRoot 'viewer/Release/skate3_viewer.exe'}
}
if(-not (Test-Path -LiteralPath $exe -PathType Leaf)){throw 'Viewer not built. Run BUILD_VIEWER.cmd first.'}
if(-not $Map){
    $localMap=Join-Path $projectRoot 'private/University.skate'
    $Map=if(Test-Path -LiteralPath $localMap -PathType Leaf){$localMap}else{'University.skate'} # the retail world stream by name
}
$viewerArgs=@($Map)
if($Mode -eq 'Deck'){
    $deckProfile=if($BoardProfile){$BoardProfile}else{'retail'} # built by the game from your db.big (tools/retail_cache)
    $viewerArgs=@($deckProfile,$Map)
    if($PhysicalSkater){$viewerArgs+='--physical-skater'}
    if($Msaa -gt 0){$viewerArgs+=@('--msaa',"$Msaa")}
}
elseif($PhysicalSkater){throw '-PhysicalSkater requires -Mode Deck'}
if($MissionInspect){
    if($Mode -ne 'Deck'){throw '-MissionInspect requires -Mode Deck'}
    if(-not $MissionBundle){$MissionBundle=Join-Path $projectRoot 'private/missions/University.s3mission'}
    if(-not(Test-Path -LiteralPath $MissionBundle -PathType Leaf)){throw 'Mission bundle missing. See missions/README.md.'}
    $viewerArgs+=@('--mission-inspect',$MissionInspect,'--mission-bundle',$MissionBundle)
}

# Uncapped render rate in every mode; the deck physics stays fixed-step.
$viewerArgs+='--no-vsync'
if($Frames -gt 0){$viewerArgs+=@('--frames',"$Frames")}
if($Validation){$viewerArgs+='--validation'}
Write-Output "Viewer: $exe"
Write-Output "Map: $Map"
Push-Location -LiteralPath $projectRoot
try{& $exe @viewerArgs;$viewerExit=$LASTEXITCODE}finally{Pop-Location}
exit $viewerExit
