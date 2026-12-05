# Consolidated diagnostic gate. No supplied report or environment flag may activate DSP.
function Get-ApexPlaylistActivationGate {
    param([string]$Configuration,[bool]$FullSuite,[bool]$TestsPassed,
          [object]$Ultra,[object]$Fallback,[hashtable[]]$Allocation=@(),
          [hashtable[]]$Dynamic=@())
    # Inputs must come from the same run's strict stdout validators, not external JSON.
    $checks=[ordered]@{}
    $checks['full_release_suite'] = $FullSuite -and $TestsPassed -and $Configuration -ceq 'Release'
    $checks['ultra_matrix'] = $null -ne $Ultra -and $Ultra.complete -eq $true -and $Ultra.observedCells -eq 48 -and $Ultra.configuration -ceq $Configuration
    $checks['fallback_matrix'] = $null -ne $Fallback -and $Fallback.complete -eq $true -and $Fallback.observedCells -eq 48 -and $Fallback.configuration -ceq $Configuration
    $checks['natural_dual_deadlines'] = $checks['fallback_matrix'] -and $Fallback.routes[1].allTimingAndReadinessPass -eq $true
    $checks['partial_fallback_deadlines'] = $checks['fallback_matrix'] -and $Fallback.routes[2].allTimingPass -eq $true
    $checks['full_fallback_deadlines'] = $checks['fallback_matrix'] -and $Fallback.routes[3].allTimingPass -eq $true
    $checks['continuous_allocation_matrix'] = $Allocation.Count -eq 48
    $dirty=0;$audited=0
    foreach($row in $Allocation){$dirty += [int]$row.dirty;$audited += [int]$row.callbacks}
    $checks['intercepted_owner_allocation'] = $checks['continuous_allocation_matrix'] -and $audited -eq 4032 -and $dirty -eq 0
    $checks['dynamic_edit_matrix'] = $Dynamic.Count -eq 36
    $checks['production_predictive_integration'] = $false
    $checks['real_asio_predictive_pcm_and_deadlines'] = $false
    $checks['independent_release_debug_review'] = $false
    $checks['complete_allocator_and_concurrent_edit_review'] = $false
    $blockers=@($checks.Keys | Where-Object { -not $checks[$_] })
    [pscustomobject][ordered]@{schemaVersion=1;policy='playlist-v12.19.7-diagnostic';status='BLOCKED';productionAuthorized=$false;configuration=$Configuration;checks=$checks;blockers=$blockers;allocationCells=$Allocation.Count;auditedCallbacks=$audited;dirtyCallbacks=$dirty;dynamicCells=$Dynamic.Count}
}
function Test-ApexPlaylistActivationGate {
    $routes=@(0..3 | ForEach-Object {[pscustomobject]@{allTimingPass=$true;allTimingAndReadinessPass=$true}})
    $q=[pscustomobject]@{complete=$true;observedCells=48;configuration='Release';routes=$routes}
    $a=@();foreach($rate in @(44100,48000)){foreach($block in @(64,128,256)){foreach($mode in @(0,1)){foreach($route in @(0,1,2,3)){$a+=@{callbacks=(9216/$block);dirty=0}}}}}
    $d=@(1..36|ForEach-Object {@{}})
    $g=Get-ApexPlaylistActivationGate -Configuration Release -FullSuite $true -TestsPassed $true -Ultra $q -Fallback $q -Allocation $a -Dynamic $d
    if($g.productionAuthorized -or $g.status -ne 'BLOCKED' -or $g.blockers.Count -ne 4 -or -not $g.checks.intercepted_owner_allocation){throw 'V19.7 clean diagnostic control'}
    $g=Get-ApexPlaylistActivationGate -Configuration Release -FullSuite $true -TestsPassed $false
    if($g.productionAuthorized -or $g.checks.full_release_suite -or $g.checks.ultra_matrix){throw 'V19.7 failed or absent evidence control'}
    $a[0].dirty=1
    $g=Get-ApexPlaylistActivationGate -Configuration Release -FullSuite $true -TestsPassed $true -Ultra $q -Fallback $q -Allocation $a -Dynamic $d
    if($g.checks.intercepted_owner_allocation -or $g.productionAuthorized){throw 'V19.7 dirty allocation control'}
    $routes[3].allTimingPass=$false
    $g=Get-ApexPlaylistActivationGate -Configuration Release -FullSuite $true -TestsPassed $true -Ultra $q -Fallback $q -Allocation $a -Dynamic $d
    if($g.checks.full_fallback_deadlines -or $g.productionAuthorized){throw 'V19.7 fallback deadline control'}
    $g=Get-ApexPlaylistActivationGate -Configuration Debug -FullSuite $true -TestsPassed $true -Ultra $q -Fallback $q -Allocation $a -Dynamic $d
    if($g.checks.full_release_suite -or $g.checks.ultra_matrix -or $g.productionAuthorized){throw 'V19.7 configuration mismatch control'}
    Write-Host '[PLAYLIST-V19-ACTIVATION-SELFTEST] controls=5/5'
}
