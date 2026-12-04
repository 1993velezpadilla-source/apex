# V12.17.6: diagnostic, fail-closed release qualification.
# Input is authoritative stdout rows AFTER the strict graph evidence gate.
# This report is never a runtime activation token.
function Get-ApexPlaylistReleaseQualification {
    param([hashtable[]]$ExtendedRows=@(),[hashtable[]]$AllocationRows=@(),[string]$Configuration)
    $cells=@()
    $seen=@{}
    $invalid=$false
    foreach($r in $ExtendedRows) {
        $key="$($r.rate)/$($r.block)/$($r.mode)/$($r.route)"
        if($seen.ContainsKey($key) -or $r.rate -notin @(44100,48000) -or $r.block -notin @(64,128,256) -or $r.mode -notin @(0,1) -or $r.route -notin @(0,1,2)) {
            $invalid=$true; break
        }
        $seen[$key]=$true
        $budget=$r.block*1000000.0/$r.rate
        $valid=$true
        foreach($field in @('p99_us','boundary_us','budget_us','overruns','startup_over','steady_over','ready','missed','submitted','completed','max_delta','compared','failures','callbacks')) {
            if(-not $r.ContainsKey($field) -or $null -eq $r[$field] -or [double]::IsNaN([double]$r[$field]) -or [double]::IsInfinity([double]$r[$field]) -or [double]$r[$field] -lt 0) {
                $valid=$false;break
            }
        }
        if(-not $valid){$invalid=$true;break}
        $jobs=if($r.route -eq 0){0}elseif($r.mode -eq 0){4}else{8}
        $pcm=if($r.route -eq 0){0}else{192*$r.block}
        if($r.callbacks -ne 96 -or $r.compared -ne $pcm -or $r.failures -ne 0 -or $r.max_delta -gt 0.00001 -or
           $r.submitted -ne $jobs -or $r.completed -ne $jobs -or ($r.ready+$r.missed) -ne $jobs -or
           ($r.route -eq 2 -and $r.ready -ne ($jobs/2)) -or
           [math]::Abs($r.budget_us-$budget) -gt 0.002 -or $r.overruns -gt 96 -or
           ($r.startup_over+$r.steady_over) -ne $r.overruns -or $r.p99_us -lt $r.boundary_us -or $r.boundary_us -le 0) {
            $invalid=$true;break
        }
        $cells += [pscustomobject][ordered]@{
            rate=[int]$r.rate; block=[int]$r.block; mode=[int]$r.mode; route=[int]$r.route
            budgetUs=$budget; boundaryUs=$r.boundary_us; worstUs=$r.p99_us
            overruns=[int]$r.overruns; startupOverruns=[int]$r.startup_over; steadyOverruns=[int]$r.steady_over
            misses=[int]$r.missed; pcmCompared=[int]$r.compared
            boundaryPass=($r.boundary_us -le $budget)
            timingPass=($r.overruns -eq 0 -and $r.p99_us -le $budget)
        }
    }
    $complete=(-not $invalid) -and $seen.Count -eq 36
    $natural=@($cells | Where-Object {$_.route -eq 1})
    $fallback=@($cells | Where-Object {$_.route -eq 2})
    $naturalPassing=@($natural | Where-Object {$_.timingPass -and $_.misses -eq 0}).Count
    $fallbackPassing=@($fallback | Where-Object {$_.timingPass}).Count
    $naturalBoundaryPassing=@($natural | Where-Object {$_.boundaryPass -and $_.misses -eq 0}).Count
    $allocSeen=@{};$allocInvalid=$false;$dirty=0;$audited=0
    foreach($r in $AllocationRows) {
        $key="$($r.block)/$($r.mode)/$($r.route)"
        if($allocSeen.ContainsKey($key) -or $r.block -notin @(64,256) -or $r.mode -notin @(0,1) -or $r.route -notin @(0,1,2)){
            $allocInvalid=$true;break
        }
        $valid=$true
        foreach($field in @('callbacks','control_clean','control_positive','dirty','clean','failures','max_delta','compared')) {
            if(-not $r.ContainsKey($field) -or $null -eq $r[$field] -or [double]::IsNaN([double]$r[$field]) -or [double]::IsInfinity([double]$r[$field]) -or [double]$r[$field] -lt 0){$valid=$false;break}
        }
        $pcm=if($r.route -eq 0){0}else{96*$r.block}
        if(-not $valid -or $r.callbacks -ne 48 -or $r.control_clean -ne 0 -or $r.control_positive -ne 2 -or ($r.dirty+$r.clean) -ne 48 -or $r.failures -ne 0 -or $r.max_delta -gt 0.00001 -or $r.compared -ne $pcm){
            $allocInvalid=$true;break
        }
        $allocSeen[$key]=$true;$dirty+=[int]$r.dirty;$audited+=[int]$r.callbacks
    }
    $allocComplete=(-not $allocInvalid) -and $allocSeen.Count -eq 12
    $naturalPass=$complete -and $naturalPassing -eq 12
    $fallbackPass=$complete -and $fallbackPassing -eq 12
    $allocPass=$allocComplete -and $dirty -eq 0
    $blockers=@('no_production_callback_integration','no_continuous_atomic_cached_dense_qualification','single_predictive_boundary_only_in_extended_stress','no_device_deadline_qualification','allocator_interception_partial_coverage')
    if(-not $complete){$blockers+='missing_or_invalid_extended_stress'}
    if(-not $allocComplete){$blockers+='missing_or_invalid_cached_allocation_evidence'}
    if(-not $naturalPass){$blockers+='natural_deadline_or_readiness_not_met'}
    if(-not $fallbackPass){$blockers+='fallback_deadline_not_met'}
    if($allocComplete -and -not $allocPass){$blockers+='intercepted_callback_allocation_detected'}
    if($Configuration -cne 'Release'){$blockers+='not_release_build'}
    [pscustomobject][ordered]@{
        schemaVersion=2;policy='playlist-v12.17.6-diagnostic';configuration=$Configuration
        status='BLOCKED';productionAuthorized=$false
        extendedEvidenceComplete=$complete;extendedEvidenceInvalid=$invalid;extendedCells=$seen.Count
        naturalTimingPass=$naturalPass;naturalPassingCells=$naturalPassing;naturalBoundaryPassingCells=$naturalBoundaryPassing
        fallbackTimingPass=$fallbackPass;fallbackPassingCells=$fallbackPassing
        allocationEvidenceComplete=$allocComplete;allocationEvidenceInvalid=$allocInvalid;allocationCells=$allocSeen.Count
        interceptedAllocationPass=$allocPass;auditedCallbacks=$audited;dirtyCallbacks=$dirty
        blockers=$blockers;cells=$cells
    }
}

function Test-ApexPlaylistReleaseQualification {
    $stress=@();$alloc=@()
    foreach($rate in @(44100,48000)){foreach($block in @(64,128,256)){foreach($mode in @(0,1)){foreach($route in @(0,1,2)){
        $budget=$block*1000000.0/$rate
        $jobs=if($route -eq 0){0}elseif($mode -eq 0){4}else{8}
        $ready=if($route -eq 2){$jobs/2}else{$jobs}
        $stress+=@{rate=$rate;block=$block;mode=$mode;route=$route;callbacks=96;compared=$(if($route -eq 0){0}else{192*$block});failures=0;max_delta=0;submitted=$jobs;completed=$jobs;ready=$ready;missed=$jobs-$ready;budget_us=$budget;boundary_us=$budget*0.5;p99_us=$budget*0.8;overruns=0;startup_over=0;steady_over=0}
    }}}}
    foreach($block in @(64,256)){foreach($mode in @(0,1)){foreach($route in @(0,1,2)){
        $alloc+=@{block=$block;mode=$mode;route=$route;callbacks=48;compared=$(if($route -eq 0){0}else{96*$block});failures=0;max_delta=0;control_clean=0;control_positive=2;dirty=0;clean=48}
    }}}
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows $stress -AllocationRows $alloc -Configuration Release
    if(-not $q.extendedEvidenceComplete -or -not $q.allocationEvidenceComplete -or -not $q.naturalTimingPass -or -not $q.fallbackTimingPass -or -not $q.interceptedAllocationPass -or $q.productionAuthorized -or $q.status -ne 'BLOCKED'){throw 'V17 qualification clean control'}
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows $stress[0..34] -AllocationRows $alloc -Configuration Release
    if($q.extendedEvidenceComplete -or $q.productionAuthorized){throw 'V17 qualification missing stress control'}
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows ($stress+$stress[0]) -AllocationRows $alloc -Configuration Release
    if(-not $q.extendedEvidenceInvalid -or $q.productionAuthorized){throw 'V17 qualification duplicate control'}
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows $stress -AllocationRows @() -Configuration Release
    if($q.allocationEvidenceComplete -or $q.productionAuthorized){throw 'V17 qualification missing allocation control'}
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows $stress -AllocationRows $alloc -Configuration Debug
    if('not_release_build' -notin $q.blockers -or $q.productionAuthorized){throw 'V17 qualification Debug control'}
    $stress[1].p99_us=$stress[1].budget_us*2;$stress[1].overruns=1;$stress[1].startup_over=1
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows $stress -AllocationRows $alloc -Configuration Release
    if(-not $q.extendedEvidenceComplete -or $q.naturalTimingPass -or $q.naturalBoundaryPassingCells -ne 12 -or $q.productionAuthorized){throw 'V17 qualification tail overrun control'}
    $stress[2].p99_us=$stress[2].budget_us*2;$stress[2].overruns=1;$stress[2].steady_over=1
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows $stress -AllocationRows $alloc -Configuration Release
    if($q.fallbackTimingPass -or $q.productionAuthorized){throw 'V17 qualification fallback overrun control'}
    $alloc[0].dirty=1;$alloc[0].clean=47
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows $stress -AllocationRows $alloc -Configuration Release
    if(-not $q.allocationEvidenceComplete -or $q.interceptedAllocationPass -or $q.productionAuthorized){throw 'V17 qualification allocation incidence control'}
    $stress[1].p99_us=[double]::NaN
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows $stress -AllocationRows $alloc -Configuration Release
    if(-not $q.extendedEvidenceInvalid -or $q.productionAuthorized){throw 'V17 qualification nonfinite control'}
    $alloc[0].control_positive=0
    $q=Get-ApexPlaylistReleaseQualification -ExtendedRows $stress -AllocationRows $alloc -Configuration Release
    if(-not $q.allocationEvidenceInvalid -or $q.productionAuthorized){throw 'V17 qualification invalid interception control'}
    Write-Host '[PLAYLIST-V17-QUALIFICATION-SELFTEST] controls=10/10'
}
