# V12.16.6: diagnostic qualification only. Never enables the engine.
# Call only after strict evidence validation. No command-line override for
# missing production capabilities. Timings from CI are not device proof.
function Get-ApexPlaylistReadiness {
    param([hashtable[]]$Rows,[string]$Configuration)
    $cells = @()
    $seen = @{}
    $requiredFields = @('block','mode','route','callbacks','tracks','active','submitted','completed','ready','missed','hits','overflow','compared','failures','max_delta','p99_us','boundary_us','startup_other_max_us','steady_max_us','budget_us','overruns','startup_over','steady_over','gate_us')
    $structuralBlockers = @('atomic_group_not_integrated_in_live_graph','reusable_lifecycle_not_integrated_in_live_graph','single_predictive_boundary_only','no_device_deadline_qualification','no_complete_callback_allocator_audit','no_48khz_dense_graph_qualification')
    $invalid = $false
    foreach ($r in $Rows) {
        foreach ($field in $requiredFields) {
            if (-not $r.ContainsKey($field) -or $null -eq $r[$field] -or
                [double]::IsNaN([double]$r[$field]) -or [double]::IsInfinity([double]$r[$field]) -or
                [double]$r[$field] -lt 0) { $invalid=$true; break }
        }
        if ($invalid) { break }
        $id = "$($r.block)/$($r.mode)/$($r.route)"
        if ($seen.ContainsKey($id) -or $r.block -notin @(64,256) -or $r.mode -notin @(0,1) -or $r.route -notin @(0,1,2)) {
            $invalid=$true; break
        }
        $seen[$id]=$true
        $expectedActive = if ($r.mode -eq 0) { 4 } else { 8 }
        $expectedPcm = if ($r.route -eq 0) { 0 } else { 192*$r.block }
        $expectedJobs = if ($r.route -eq 0) { 0 } else { 4 }
        $expectedOverflow = if ($r.route -eq 0) { 0 } else { $expectedActive-4 }
        $budget = $r.block*1000000.0/44100.0
        if ($r.tracks -ne 64 -or $r.active -ne $expectedActive -or $r.callbacks -ne 96 -or
            $r.compared -ne $expectedPcm -or $r.failures -ne 0 -or $r.max_delta -gt 0.00001 -or
            [math]::Abs($r.budget_us-$budget) -gt 0.002 -or
            $r.submitted -ne $expectedJobs -or $r.completed -ne $expectedJobs -or
            $r.overflow -ne $expectedOverflow -or $r.ready+$r.missed -ne $expectedJobs -or $r.hits -ne $r.ready -or
            $r.overruns -gt 96 -or $r.startup_over+$r.steady_over -ne $r.overruns -or
            $r.p99_us -lt $r.boundary_us -or $r.p99_us -lt $r.steady_max_us -or $r.p99_us -lt $r.startup_other_max_us -or
            $r.steady_max_us -le 0 -or $r.boundary_us -le 0 -or
            ($r.route -eq 2 -and ($r.ready -ne 2 -or $r.missed -ne 2)) -or
            ($r.route -ne 2 -and $r.gate_us -ne 0)) { $invalid=$true; break }
        # P99 is the maximum at n=96; check worst observed callback, not
        # only the intended boundary. No margin claimed from a rounded zero.
        $timingPass = $r.overruns -eq 0 -and $r.p99_us -le $budget
        $cells += [ordered]@{
            block=[int]$r.block; mode=[int]$r.mode; route=[int]$r.route
            budgetUs=$budget; worstUs=$r.p99_us; boundaryUs=$r.boundary_us
            otherStartupMaxUs=$r.startup_other_max_us; steadyMaxUs=$r.steady_max_us
            startupOverruns=[int]$r.startup_over; steadyOverruns=[int]$r.steady_over
            misses=[int]$r.missed; capacityRejected=[int]$r.overflow
            timingPass=$timingPass
        }
    }
    $complete = (-not $invalid) -and $seen.Count -eq 12
    $natural = @($cells | Where-Object { $_.route -eq 1 })
    $forced = @($cells | Where-Object { $_.route -eq 2 })
    $naturalPass = $complete -and $natural.Count -eq 4 -and @($natural | Where-Object { -not $_.timingPass -or $_.misses -ne 0 }).Count -eq 0
    $fallbackPass = $complete -and $forced.Count -eq 4 -and @($forced | Where-Object { -not $_.timingPass }).Count -eq 0
    $blockers = @($structuralBlockers)
    if (-not $complete) { $blockers += 'invalid_or_incomplete_stress_evidence' }
    if ($Configuration -cne 'Release') { $blockers += 'not_release_build' }
    if (-not $naturalPass) { $blockers += 'natural_route_deadline_or_readiness_not_met' }
    if (-not $fallbackPass) { $blockers += 'fallback_deadline_not_met' }
    [pscustomobject][ordered]@{
        schemaVersion=1; policy='playlist-v12.16.6-diagnostic'; configuration=$Configuration
        status='BLOCKED'; productionAuthorized=$false
        completeStressEvidence=$complete; observedCells=$seen.Count
        naturalTimingPass=$naturalPass; fallbackTimingPass=$fallbackPass
        blockers=$blockers; cells=$cells
    }
}

# Deterministic positive and negative controls for the classifier, not DSP.
function Test-ApexPlaylistReadinessClassifier {
    $rows = @()
    foreach ($block in @(64,256)) {
        foreach ($mode in @(0,1)) {
            foreach ($route in @(0,1,2)) {
                $budget=$block*1000000.0/44100.0
                $active=if($mode -eq 0){4}else{8}
                $jobs=if($route -eq 0){0}else{4}
                $hits=if($route -eq 2){2}else{$jobs}
                $rows+=@{block=$block;mode=$mode;route=$route;callbacks=96;tracks=64;active=$active;submitted=$jobs;completed=$jobs;ready=$hits;missed=$jobs-$hits;hits=$hits;overflow=$(if($route -eq 0){0}else{$active-4});compared=$(if($route -eq 0){0}else{192*$block});failures=0;max_delta=0.0;p99_us=$budget*0.8;boundary_us=$budget*0.7;startup_other_max_us=$budget*0.8;steady_max_us=$budget*0.6;budget_us=$budget;overruns=0;startup_over=0;steady_over=0;gate_us=0.0}
            }
        }
    }
    $clean=Get-ApexPlaylistReadiness -Rows $rows -Configuration Release
    if (-not $clean.completeStressEvidence -or -not $clean.naturalTimingPass -or -not $clean.fallbackTimingPass -or $clean.productionAuthorized -or $clean.status -ne 'BLOCKED') { throw 'Readiness clean control failed' }
    $missing=Get-ApexPlaylistReadiness -Rows $rows[0..10] -Configuration Release
    if ($missing.completeStressEvidence -or $missing.productionAuthorized) { throw 'Readiness missing control failed' }
    $duplicate=Get-ApexPlaylistReadiness -Rows ($rows+$rows[0]) -Configuration Release
    if ($duplicate.completeStressEvidence -or $duplicate.productionAuthorized) { throw 'Readiness duplicate control failed' }
    $debug=Get-ApexPlaylistReadiness -Rows $rows -Configuration Debug
    if ($debug.productionAuthorized -or 'not_release_build' -notin $debug.blockers) { throw 'Readiness Debug control failed' }
    $rows[1].p99_us=$rows[1].budget_us*2
    $rows[1].overruns=1;$rows[1].startup_over=1
    $slow=Get-ApexPlaylistReadiness -Rows $rows -Configuration Release
    if (-not $slow.completeStressEvidence -or $slow.naturalTimingPass -or $slow.productionAuthorized) { throw 'Readiness overrun control failed' }
    $rows[1].max_delta=0.1
    $bad=Get-ApexPlaylistReadiness -Rows $rows -Configuration Release
    if ($bad.completeStressEvidence -or $bad.productionAuthorized) { throw 'Readiness PCM control failed' }
    $rows[1].max_delta=[double]::NaN
    $nan=Get-ApexPlaylistReadiness -Rows $rows -Configuration Release
    if ($nan.completeStressEvidence -or $nan.productionAuthorized) { throw 'Readiness nonfinite control failed' }
    Write-Host '[PLAYLIST-READINESS-SELFTEST] controls=7/7'
}
