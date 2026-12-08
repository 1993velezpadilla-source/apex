# Called by run_apex_tests.ps1 after the runner and fixtures have been built.
. (Join-Path $PSScriptRoot 'test_result_tools.ps1')
. (Join-Path $PSScriptRoot 'playlist_readiness.ps1')
. (Join-Path $PSScriptRoot 'playlist_readiness_v17.ps1')
. (Join-Path $PSScriptRoot 'playlist_readiness_v18.ps1')
. (Join-Path $PSScriptRoot 'playlist_activation_gate_v19.ps1')

# V12.16: fail closed on missing, malformed or inconsistent predictive
# graph evidence. Scope is the full suite, APEX.Arrangement, or an exact
# name of one of these protected fixtures. Read authoritative stdout, not the
# bounded diagnostic summary. Timing observations are not correctness gates.
function Assert-ApexPredictiveGraphEvidence {
    param([string]$StdoutPath,[string]$Category,[string]$Name)
    $definitions = @(
        @{ Tag='DYNAMIC-DIRECT'; Test='playlist.pitch.startup.graph.multiclip.cached.dynamic.invalidation'; Fields='rate block mode route callbacks edits submitted worker_jobs hits rejected missed late direct_hits direct_rejects parameter_rejects epoch_rejects compared worker_max_us boundary_max_us p99_us budget_us gate_max_us overruns max_delta failures' }
        @{ Tag='CONTINUOUS-DIRECT-ALLOC'; Test='playlist.pitch.startup.graph.multiclip.cached.continuous.allocation'; Fields='rate block mode route callbacks loops captures submitted jobs recycled late hits rejected duplicates overflow startups direct_hits direct_rejects missed active control_clean control_positive capture_blocks boundary_blocks fallback_blocks startup_blocks steady_blocks dirty_capture dirty_boundary dirty_fallback dirty_startup dirty_steady dirty_dispatch dirty_scheduler dirty_overlap dirty clean compared max_delta failures' }
        @{ Tag='EXTENDED-STRESS'; Test='playlist.pitch.startup.graph.multiclip.extended.stress'; Fields='rate block mode route callbacks tracks active captures submitted completed ready missed late overlap hits rejected duplicates overflow startups compared worker_max_us boundary_us startup_other_max_us steady_max_us p50_us p95_us p99_us startup_blocks startup_over steady_over budget_us gate_us overruns max_delta failures' }
        @{ Tag='CACHED-ALLOC'; Test='playlist.pitch.startup.graph.multiclip.cached.allocation'; Fields='block mode route callbacks captures prepared hits rejected duplicates overflow startups attempts commits aborts shadow validated cached control_clean control_positive capture_blocks boundary_blocks startup_blocks steady_blocks dirty_capture dirty_boundary dirty_startup dirty_steady dirty clean compared max_delta failures' }
        @{ Tag='CACHED-BOUNDARY'; Test='playlist.pitch.startup.graph.multiclip.cached.boundary'; Fields='block mode route callbacks captures prepared hits rejected duplicates overflow startups attempts commits aborts shadow validated cached boundary_us prepare_max_us compared max_delta failures' }
        @{ Tag='ADAPTIVE-GROUP'; Test='playlist.pitch.startup.graph.multiclip.adaptive'; Fields='block mode route callbacks admitted captures prepared hits rejected duplicates overflow startups attempts commits aborts shadow validated compared max_delta failures' }
        @{ Tag='ATOMIC-RECYCLE'; Test='playlist.pitch.startup.graph.multiclip.atomic.recycle'; Fields='block mode route callbacks loops captures submitted jobs recycled late hits rejected duplicates overflow startups attempts commits aborts shadow validated boundary_max_us gate_max_us compared max_delta failures' }
        @{ Tag='ATOMIC-GRAPH'; Test='playlist.pitch.startup.graph.multiclip.atomic'; Fields='block mode route callbacks captures prepared hits rejected duplicates overflow startups attempts commits aborts shadow validated compared max_delta failures' }
        @{ Tag='STRESS64'; Test='playlist.pitch.startup.graph.multiclip.stress64'; Fields='block mode route callbacks tracks active captures submitted completed ready missed late overlap hits rejected duplicates overflow startups compared worker_max_us boundary_us startup_other_max_us steady_max_us p50_us p95_us p99_us startup_blocks startup_over steady_over budget_us gate_us overruns max_delta failures' }
        @{ Tag='REUSABLE-GROUP'; Test='playlist.pitch.startup.native.reusable.group'; Fields='block mode route callbacks accepted stale missing cancelled blocked old replay swaps compared max_delta failures' }
        @{ Tag='ATOMIC-GROUP'; Test='playlist.pitch.startup.native.atomic.group'; Fields='block mode route callbacks prepared published swaps accepted stale missing replay compared max_delta failures' }
        @{ Tag='MULTICLIP-CONCURRENT'; Test='playlist.pitch.startup.graph.multiclip.concurrent'; Fields='block mode route callbacks captures submitted completed ready missed late overlap hits rejected duplicates overflow startups compared worker_max_us boundary_us p99_us budget_us gate_us overruns max_delta failures' }
        @{ Tag='MULTICLIP-POOL'; Test='playlist.pitch.startup.graph.multiclip.pool'; Fields='block mode route callbacks captures prepared hits rejected duplicates overflow startups compared max_delta failures' }
        @{ Tag='PREPARED-GRAPH'; Test='playlist.pitch.startup.graph.prepared.dispatch'; Fields='block mode route callbacks captures hits rejected followups startups compared prepare_us attempt_us max_delta failures' }
        @{ Tag='ASYNC-GRAPH'; Test='playlist.pitch.startup.graph.async.worker'; Fields='block mode route callbacks captures ready missed hits rejected overlap startups compared prepare_us boundary_us p99_us budget_us overruns max_delta failures' }
        @{ Tag='CONTINUOUS-REFILL'; Test='playlist.pitch.startup.graph.continuous.refill'; Fields='block mode route callbacks loops submitted worker_jobs recycled hits missed late overlap startups compared worker_max_us boundary_max_us p99_us max_us budget_us overruns max_delta failures' }
        @{ Tag='DYNAMIC-INVALIDATION'; Test='playlist.pitch.startup.graph.dynamic.invalidation'; Fields='block mode route callbacks edits submitted worker_jobs hits rejected missed late compared worker_max_us boundary_max_us p99_us budget_us gate_max_us overruns max_delta failures' }
    )
    $selected = @($definitions | Where-Object {
        if ($Name) { $_.Test -eq $Name }
        else { (-not $Category) -or $Category -eq 'APEX.Arrangement' }
    })
    if ($selected.Count -eq 0) { return @{ legacy=@();extended=@();allocation=@();continuousAllocation=@();dynamic=@() } }
    if (-not (Test-Path -LiteralPath $StdoutPath -PathType Leaf)) {
        throw 'Predictive graph evidence: stdout is missing.'
    }
    $stressRows = @()
    $extendedRows = @()
    $allocationRows = @()
    $continuousAllocationRows = @()
    $dynamicRows = @()
    $culture = [Globalization.CultureInfo]::InvariantCulture
    foreach ($def in $selected) {
        $tag = $def.Tag
        $prefix = "[PLAYLIST-$tag]"
        $fields = $def.Fields.Split(' ')
        $seen = @{}
        foreach ($line in [IO.File]::ReadLines($StdoutPath)) {
            if (-not $line.StartsWith($prefix,[StringComparison]::Ordinal)) { continue }
            $parts = $line.Split(' ')
            if ($parts.Count -ne ($fields.Count + 1) -or $parts[0] -cne $prefix) {
                throw "Predictive graph evidence $tag : malformed row."
            }
            $r = @{}
            for ($i=0; $i -lt $fields.Count; ++$i) {
                $key = $fields[$i]
                $numeric = if ($key.EndsWith('_us') -or $key -eq 'max_delta') { '[0-9]+[.,][0-9]+' } else { '[0-9]+' }
                $pattern = '\A' + [regex]::Escape($key) + '=(' + $numeric + ')\z'
                $match = [regex]::Match($parts[$i+1],$pattern)
                if (-not $match.Success) { throw "Predictive graph evidence $tag : invalid field $key." }
                $value = [double]::Parse($match.Groups[1].Value.Replace(',','.'),[Globalization.NumberStyles]::AllowDecimalPoint,$culture)
                if ([double]::IsNaN($value) -or [double]::IsInfinity($value)) {
                    throw "Predictive graph evidence $tag : non-finite field $key."
                }
                if ($key -notlike '*_us' -and $key -ne 'max_delta' -and $value -gt [int]::MaxValue) {
                    throw "Predictive graph evidence $tag : integer overflow in $key."
                }
                $r[$key]=$value
            }
            $continuousAlloc = $tag -eq 'CONTINUOUS-DIRECT-ALLOC'
            $extended = $tag -eq 'EXTENDED-STRESS' -or $continuousAlloc -or $tag -eq 'DYNAMIC-DIRECT'
            $id = if ($extended) { "$($r.rate)/$($r.block)/$($r.mode)/$($r.route)" } else { "$($r.block)/$($r.mode)/$($r.route)" }
            $validBlock = if ($extended) { $r.block -in @(64,128,256) -and $r.rate -in @(44100,48000) } else { $r.block -in @(64,256) }
            $validRoutes = if ($continuousAlloc) { @(0,1,2,3) } else { @(0,1,2) }
            if (-not $validBlock -or $r.mode -notin @(0,1) -or $r.route -notin $validRoutes -or $seen.ContainsKey($id)) {
                throw "Predictive graph evidence $tag : unexpected or duplicate cell $id."
            }
            $seen[$id]=$true
            $cb = switch ($tag) {
                'CONTINUOUS-DIRECT-ALLOC' { 9216 / $r.block }
                'EXTENDED-STRESS' { 96 }
                'ATOMIC-RECYCLE' { 9216 / $r.block }
                'STRESS64' { 96 }
                'REUSABLE-GROUP' { 12 }
                'ATOMIC-GROUP' { 4 }
                'CONTINUOUS-REFILL' { 9216 / $r.block }
                'DYNAMIC-DIRECT' { 12288 / $r.block }
                'DYNAMIC-INVALIDATION' { 12288 / $r.block }
                default { 48 }
            }
            $pcm = if ($tag -eq 'REUSABLE-GROUP') { 96*$r.block } elseif ($tag -eq 'ATOMIC-GROUP') { 32*$r.block } elseif ($r.route -eq 0) { 0 } else { $cb * $r.block * 2 }
            $ok = $r.callbacks -eq $cb -and $r.compared -eq $pcm -and $r.failures -eq 0 -and $r.max_delta -le 0.00001
            if ($r.ContainsKey('overruns')) {
                $rate = if ($extended) { $r.rate } else { 44100.0 }
                $ok = $ok -and $r.overruns -le $cb -and [math]::Abs($r.budget_us - ($r.block*1000000.0/$rate)) -le 0.002
            }
            $active = if ($r.route -eq 0) { 0 } else { 1 }
            switch ($tag) {
                'CONTINUOUS-DIRECT-ALLOC' {
                    $a = if ($r.mode -eq 0) {4} else {8}
                    $fallback = if ($r.route -ge 2) {2} else {0}
                    $reject = if ($r.route -eq 2) {2} else {0}
                    $late = if ($r.route -eq 3) {2} else {0}
                    $hit = 5*$a*$active-$fallback
                    $ok = $ok -and $r.max_delta -eq 0 -and $r.loops -eq 6 -and $r.active -eq $a -and $r.captures -eq ($a*$active) -and $r.duplicates -eq ($a*$active) -and $r.overflow -eq 0 -and $r.submitted -eq (5*$active) -and $r.jobs -eq (5*$a*$active) -and $r.recycled -eq (4*$active) -and $r.late -eq $late -and $r.missed -eq $late -and $r.hits -eq $hit -and $r.direct_hits -eq $hit -and $r.rejected -eq $reject -and $r.direct_rejects -eq $reject -and $r.startups -eq (6*$a-$hit)
                    $ok = $ok -and $r.control_clean -eq 0 -and $r.control_positive -eq 2 -and $r.capture_blocks -eq 1 -and $r.fallback_blocks -eq $fallback -and ($r.boundary_blocks+$r.fallback_blocks) -eq 5 -and ($r.capture_blocks+$r.boundary_blocks+$r.fallback_blocks+$r.startup_blocks+$r.steady_blocks) -eq $cb
                    foreach($kind in @('capture','boundary','fallback','startup','steady')){
                        $ok = $ok -and $r["dirty_$kind"] -le $r["${kind}_blocks"]
                    }
                    $ok = $ok -and ($r.dirty_capture+$r.dirty_boundary+$r.dirty_fallback+$r.dirty_startup+$r.dirty_steady) -eq $r.dirty -and ($r.dirty_dispatch+$r.dirty_scheduler-$r.dirty_overlap) -eq $r.dirty -and $r.dirty_overlap -le $r.dirty_dispatch -and $r.dirty_overlap -le $r.dirty_scheduler -and ($r.dirty+$r.clean) -eq $cb
                }
                'EXTENDED-STRESS' {
                    $activeCount = if ($r.mode -eq 0) { 4 } else { 8 }
                    $fullyCovered = if ($r.hits -eq $activeCount) { 1 } else { 0 }
                    $ok = $ok -and $r.tracks -eq 64 -and $r.active -eq $activeCount -and $r.captures -eq ($activeCount*$active) -and $r.submitted -eq $r.captures -and $r.completed -eq $r.submitted -and ($r.ready+$r.missed) -eq $r.submitted -and $r.late -eq $r.missed -and $r.hits -eq $r.ready -and $r.rejected -eq 0 -and $r.duplicates -eq ($activeCount*$active) -and $r.overflow -eq 0 -and $r.startups -eq ($activeCount*96*$r.block/1536-$r.hits) -and $r.overlap -le 95
                    $ok = $ok -and $r.startup_blocks -eq (96*$r.block/1536-$fullyCovered) -and ($r.startup_over+$r.steady_over) -eq $r.overruns -and $r.startup_over -le $r.startup_blocks -and $r.steady_over -le (96-$r.startup_blocks) -and $r.p50_us -le $r.p95_us -and $r.p95_us -le $r.p99_us -and $r.steady_max_us -gt 0 -and $r.steady_max_us -le $r.p99_us -and $r.startup_other_max_us -le $r.p99_us -and $r.boundary_us -le $r.p99_us
                    if ($r.route -eq 0) { $ok = $ok -and $r.overlap -eq 0 -and $r.worker_max_us -eq 0 }
                    if ($r.route -eq 2) { $ok = $ok -and $r.ready -eq ($activeCount/2) -and $r.missed -eq ($activeCount/2) -and $r.overlap -gt 0 }
                    else { $ok = $ok -and $r.gate_us -eq 0 }
                }
                'CACHED-ALLOC' {
                    $commit = if ($r.route -eq 1) { 1 } else { 0 }
                    $abort = if ($r.route -eq 2) { 1 } else { 0 }
                    $cached = if ($r.route -eq 1) { 4 } elseif ($r.route -eq 2) { 3+$r.mode } else { 0 }
                    $ok = $ok -and $r.captures -eq (4*$active) -and $r.prepared -eq (4*$active) -and $r.duplicates -eq (4*$active) -and $r.overflow -eq $active -and $r.hits -eq (4*$commit) -and $r.rejected -eq (4*$abort) -and $r.startups -eq (5*48*$r.block/1536) -and $r.attempts -eq $active -and $r.commits -eq $commit -and $r.aborts -eq $abort -and $r.shadow -eq 0 -and $r.cached -eq $cached -and $r.validated -eq (4*$commit+3*$abort)
                    $ok = $ok -and $r.control_clean -eq 0 -and $r.control_positive -eq 2 -and $r.capture_blocks -eq 1 -and $r.boundary_blocks -eq 1 -and $r.startup_blocks -eq (48*$r.block/1536-2) -and ($r.capture_blocks+$r.boundary_blocks+$r.startup_blocks+$r.steady_blocks) -eq 48 -and $r.dirty_capture -le $r.capture_blocks -and $r.dirty_boundary -le $r.boundary_blocks -and $r.dirty_startup -le $r.startup_blocks -and $r.dirty_steady -le $r.steady_blocks -and ($r.dirty_capture+$r.dirty_boundary+$r.dirty_startup+$r.dirty_steady) -eq $r.dirty -and ($r.dirty+$r.clean) -eq 48
                }
                'CACHED-BOUNDARY' {
                    $commit = if ($r.route -eq 1) { 1 } else { 0 }
                    $abort = if ($r.route -eq 2) { 1 } else { 0 }
                    $cached = if ($r.route -eq 1) { 4 } elseif ($r.route -eq 2) { 3+$r.mode } else { 0 }
                    $ok = $ok -and $r.captures -eq (4*$active) -and $r.prepared -eq (4*$active) -and $r.duplicates -eq (4*$active) -and $r.overflow -eq $active -and $r.hits -eq (4*$commit) -and $r.rejected -eq (4*$abort) -and $r.startups -eq (5*48*$r.block/1536) -and $r.attempts -eq $active -and $r.commits -eq $commit -and $r.aborts -eq $abort -and $r.shadow -eq 0 -and $r.cached -eq $cached -and $r.validated -eq (4*$commit+3*$abort) -and $r.boundary_us -gt 0
                    if (-not $active) { $ok = $ok -and $r.prepare_max_us -eq 0 }
                    else { $ok = $ok -and $r.prepare_max_us -gt 0 }
                }
                'ADAPTIVE-GROUP' {
                    $admitted = if ($r.route -eq 0) { 0 } elseif ($r.mode -eq 1) { 8 } elseif ($r.route -eq 1) { 2 } else { 4 }
                    $commit = if ($r.route -eq 1) { 1 } else { 0 }
                    $abort = if ($r.route -eq 2) { 1 } else { 0 }
                    $ok = $ok -and $r.admitted -eq $admitted -and $r.captures -eq $admitted -and $r.prepared -eq $admitted -and $r.duplicates -eq $admitted -and $r.overflow -eq ((9-$admitted)*$active) -and $r.hits -eq ($admitted*$commit) -and $r.rejected -eq ($admitted*$abort) -and $r.startups -eq (9*48*$r.block/1536) -and $r.attempts -eq $active -and $r.commits -eq $commit -and $r.aborts -eq $abort -and $r.shadow -eq ($admitted-$abort) -and $r.validated -eq $r.shadow
                }
                'ATOMIC-RECYCLE' {
                    $commit = if ($r.route -eq 1) { 5 } elseif ($r.route -eq 2) { 3 } else { 0 }
                    $abort = if ($r.route -eq 2) { 2 } else { 0 }
                    $ok = $ok -and $r.loops -eq 6 -and $r.captures -eq (4*$active) -and $r.submitted -eq (5*$active) -and $r.jobs -eq (20*$active) -and $r.recycled -eq (4*$active) -and $r.late -eq $abort -and $r.hits -eq (4*$commit) -and $r.rejected -eq (4*$abort) -and $r.duplicates -eq (4*$active) -and $r.overflow -eq $active -and $r.startups -eq 30 -and $r.attempts -eq (5*$active) -and $r.commits -eq $commit -and $r.aborts -eq $abort -and $r.shadow -eq (4*$commit+3*$abort) -and $r.validated -eq $r.shadow -and $r.boundary_max_us -gt 0
                    if (-not $active) { $ok = $ok -and $r.gate_max_us -eq 0 }
                }
                'ATOMIC-GRAPH' {
                    $commit = if ($r.route -eq 1) { 1 } else { 0 }
                    $abort = if ($r.route -eq 2) { 1 } else { 0 }
                    $ok = $ok -and $r.captures -eq (4*$active) -and $r.prepared -eq (4*$active) -and $r.duplicates -eq (4*$active) -and $r.overflow -eq $active -and $r.hits -eq (4*$commit) -and $r.rejected -eq (4*$abort) -and $r.startups -eq (5*48*$r.block/1536) -and $r.attempts -eq $active -and $r.commits -eq $commit -and $r.aborts -eq $abort -and $r.shadow -eq (4*$commit+3*$abort) -and $r.validated -eq $r.shadow
                }
                'STRESS64' {
                    $activeCount = if ($r.mode -eq 0) { 4 } else { 8 }
                    $fullyCovered = if ($r.hits -eq $activeCount) { 1 } else { 0 }
                    $ok = $ok -and $r.tracks -eq 64 -and $r.active -eq $activeCount -and $r.captures -eq (4*$active) -and $r.submitted -eq $r.captures -and $r.completed -eq $r.submitted -and ($r.ready+$r.missed) -eq $r.submitted -and $r.late -eq $r.missed -and $r.hits -eq $r.ready -and $r.rejected -eq 0 -and $r.duplicates -eq (4*$active) -and $r.overflow -eq (($activeCount-4)*$active) -and $r.startups -eq ($activeCount*96*$r.block/1536-$r.hits) -and $r.overlap -le 95
                    $ok = $ok -and $r.startup_blocks -eq (96*$r.block/1536-$fullyCovered) -and ($r.startup_over+$r.steady_over) -eq $r.overruns -and $r.startup_over -le $r.startup_blocks -and $r.steady_over -le (96-$r.startup_blocks) -and $r.p50_us -le $r.p95_us -and $r.p95_us -le $r.p99_us -and $r.steady_max_us -gt 0 -and $r.steady_max_us -le $r.p99_us -and $r.startup_other_max_us -le $r.p99_us -and $r.boundary_us -le $r.p99_us
                    if ($r.route -eq 0) { $ok = $ok -and $r.overlap -eq 0 -and $r.worker_max_us -eq 0 }
                    if ($r.route -eq 2) { $ok = $ok -and $r.ready -eq 2 -and $r.missed -eq 2 -and $r.overlap -gt 0 }
                    else { $ok = $ok -and $r.gate_us -eq 0 }
                }
                'REUSABLE-GROUP' {
                    $accepted = if ($r.route -eq 0) { 3 } else { 2 }
                    $stale = if ($r.route -eq 1) { 1 } else { 0 }
                    $missing = if ($r.route -eq 2) { 1 } else { 0 }
                    $ok = $ok -and $r.accepted -eq $accepted -and $r.stale -eq $stale -and $r.missing -eq $missing -and $r.cancelled -eq 1 -and $r.blocked -eq $missing -and $r.old -eq 2 -and $r.replay -eq 3 -and $r.swaps -eq (4*$accepted)
                }
                'ATOMIC-GROUP' {
                    $accepted = if ($r.route -eq 0) { 1 } else { 0 }
                    $stale = if ($r.route -eq 1) { 1 } else { 0 }
                    $missing = if ($r.route -eq 2) { 1 } else { 0 }
                    $ok = $ok -and $r.prepared -eq 4 -and $r.published -eq 4 -and $r.swaps -eq (4*$accepted) -and $r.accepted -eq $accepted -and $r.stale -eq $stale -and $r.missing -eq $missing -and $r.replay -eq 1
                }
                'MULTICLIP-CONCURRENT' {
                    $ok = $ok -and $r.captures -eq (4*$active) -and $r.submitted -eq $r.captures -and $r.completed -eq $r.submitted -and ($r.ready+$r.missed) -eq $r.submitted -and $r.late -eq $r.missed -and $r.hits -eq $r.ready -and $r.rejected -eq 0 -and $r.duplicates -eq (4*$active) -and $r.overflow -eq $active -and $r.startups -eq (5*48*$r.block/1536-$r.hits) -and $r.overlap -le 47
                    if ($r.route -eq 0) { $ok = $ok -and $r.overlap -eq 0 -and $r.worker_max_us -eq 0 }
                    if ($r.route -eq 2) { $ok = $ok -and $r.ready -eq 2 -and $r.missed -eq 2 -and $r.overlap -gt 0 }
                    else { $ok = $ok -and $r.gate_us -eq 0 }
                }
                'MULTICLIP-POOL' {
                    $hit = if ($r.route -eq 1) { 4 } elseif ($r.route -eq 2) { 3 } else { 0 }
                    $reject = if ($r.route -eq 2) { 1 } else { 0 }
                    $ok = $ok -and $r.captures -eq (4*$active) -and $r.prepared -eq (4*$active) -and $r.duplicates -eq (4*$active) -and $r.overflow -eq $active -and $r.hits -eq $hit -and $r.rejected -eq $reject -and $r.startups -eq (5*48*$r.block/1536-$hit)
                }
                'PREPARED-GRAPH' {
                    $hit = if ($r.route -eq 1) { 1 } else { 0 }
                    $reject = if ($r.route -eq 2) { 1 } else { 0 }
                    $follow = if ($hit -eq 1) { if ($r.block -eq 64) { 23 } else { 41 } } else { 0 }
                    $ok = $ok -and $r.captures -eq $active -and $r.hits -eq $hit -and $r.rejected -eq $reject -and $r.followups -eq $follow
                    $ok = $ok -and $r.startups -eq (48 * $r.block / 1536 - $hit)
                }
                'ASYNC-GRAPH' {
                    $ok = $ok -and $r.captures -eq $active -and ($r.ready+$r.missed) -eq $active -and $r.hits -eq $r.ready -and $r.rejected -eq 0 -and $r.overlap -le $cb
                    $ok = $ok -and $r.startups -eq (48 * $r.block / 1536 - $r.hits)
                    if ($r.route -eq 2) { $ok = $ok -and $r.missed -eq 1 -and $r.overlap -gt 0 }
                    if ($r.route -eq 0) { $ok = $ok -and $r.overlap -eq 0 }
                }
                'CONTINUOUS-REFILL' {
                    $ok = $ok -and $r.loops -eq 6 -and ($r.hits+$r.missed) -eq (5*$active) -and $r.worker_jobs -le $r.submitted -and $r.hits -le $r.worker_jobs -and $r.late -le $r.missed -and $r.overlap -le $cb
                    $ok = $ok -and $r.startups -eq (6-$r.hits)
                    if ($active) { $ok = $ok -and $r.submitted -ge 1 -and $r.submitted -le 5 -and $r.recycled -eq ($r.submitted-1) }
                    else { $ok = $ok -and $r.submitted -eq 0 -and $r.recycled -eq 0 -and $r.overlap -eq 0 }
                    if ($r.route -eq 2) { $ok = $ok -and $r.missed -ge 1 -and $r.overlap -gt 0 }
                }
                'DYNAMIC-DIRECT' {
                    $ok = $ok -and $r.max_delta -eq 0 -and $r.edits -eq 3 -and ($r.hits+$r.rejected+$r.missed) -eq (4*$active) -and $r.hits -le 1 -and $r.parameter_rejects -le 2 -and $r.epoch_rejects -le 1 -and ($r.parameter_rejects+$r.epoch_rejects) -eq $r.rejected -and $r.direct_hits -eq $r.hits -and $r.direct_rejects -eq $r.rejected -and $r.submitted -le (4*$active) -and $r.worker_jobs -le $r.submitted -and ($r.hits+$r.rejected) -le $r.worker_jobs -and $r.late -le $r.missed
                    if ($r.route -eq 2) { $ok = $ok -and $r.submitted -eq 4 -and $r.worker_jobs -eq 4 -and $r.hits -eq 1 -and $r.parameter_rejects -eq 2 -and $r.epoch_rejects -eq 1 -and $r.missed -eq 0 -and $r.late -eq 0 }
                }
                'DYNAMIC-INVALIDATION' {
                    $ok = $ok -and $r.edits -eq 3 -and ($r.hits+$r.rejected+$r.missed) -eq (4*$active) -and $r.hits -le 1 -and $r.rejected -le 3 -and $r.submitted -le 4 -and $r.worker_jobs -le $r.submitted -and ($r.hits+$r.rejected) -le $r.worker_jobs -and $r.late -le $r.missed
                    if ($r.route -eq 0) { $ok = $ok -and $r.submitted -eq 0 }
                    if ($r.route -eq 2) { $ok = $ok -and $r.submitted -eq 4 -and $r.worker_jobs -eq 4 -and $r.hits -eq 1 -and $r.rejected -eq 3 -and $r.missed -eq 0 -and $r.late -eq 0 }
                }
            }
            if (-not $ok) { throw "Predictive graph evidence $tag : invariant violation in cell $id." }
            if ($tag -eq 'STRESS64') { $stressRows += $r }
            if ($tag -eq 'EXTENDED-STRESS') { $extendedRows += $r }
            if ($tag -eq 'CACHED-ALLOC') { $allocationRows += $r }
            if ($tag -eq 'CONTINUOUS-DIRECT-ALLOC') { $continuousAllocationRows += $r }
            if ($tag -eq 'DYNAMIC-DIRECT') { $dynamicRows += $r }
        }
        if ($tag -eq 'EXTENDED-STRESS' -or $tag -eq 'CONTINUOUS-DIRECT-ALLOC' -or $tag -eq 'DYNAMIC-DIRECT') {
            $expectedRoutes = if ($tag -eq 'CONTINUOUS-DIRECT-ALLOC') { @(0,1,2,3) } else { @(0,1,2) }
            foreach ($rate in @(44100,48000)) {
                foreach ($block in @(64,128,256)) {
                    foreach ($mode in @(0,1)) {
                        foreach ($route in $expectedRoutes) {
                            if (-not $seen.ContainsKey("$rate/$block/$mode/$route")) {
                                throw "Predictive graph evidence $tag : missing cell $rate/$block/$mode/$route."
                            }
                        }
                    }
                }
            }
            $expectedCount = 12*$expectedRoutes.Count
            Write-Host "[PLAYLIST-STRICT-GATE] suite=$tag cells=$expectedCount/$expectedCount"
        } else {
            foreach ($block in @(64,256)) {
                foreach ($mode in @(0,1)) {
                    foreach ($route in @(0,1,2)) {
                        if (-not $seen.ContainsKey("$block/$mode/$route")) {
                            throw "Predictive graph evidence $tag : missing cell $block/$mode/$route."
                        }
                    }
                }
            }
            Write-Host "[PLAYLIST-STRICT-GATE] suite=$tag cells=12/12"
        }
    }
    return @{ legacy=$stressRows;extended=$extendedRows;allocation=$allocationRows;continuousAllocation=$continuousAllocationRows;dynamic=$dynamicRows }
}

$suiteId = if ($Category) { $Category } elseif ($Name) { $Name } else { 'full-suite' }
$suiteId = $suiteId -replace '[^A-Za-z0-9_.-]', '_'
$runId = [guid]::NewGuid().ToString('N').Substring(0,12)
$startUtc = [DateTimeOffset]::UtcNow
$runDir = Join-Path (Join-Path $repositoryRoot 'evidence/runs') "$suiteId/$($startUtc.ToString('yyyyMMddTHHmmssZ'))-$Configuration-$runId"
[IO.Directory]::CreateDirectory($runDir) | Out-Null
$stdoutPath = Join-Path $runDir 'stdout.txt'
$stderrPath = Join-Path $runDir 'stderr.txt'
$resultsPath = Join-Path $runDir 'results.json'
if ($ResultsJson) { $resultsPath = [IO.Path]::GetFullPath($ResultsJson) }
if (Test-Path -LiteralPath $resultsPath) { throw "Refusing to reuse existing results JSON: $resultsPath" }
[IO.Directory]::CreateDirectory((Split-Path -Parent $resultsPath)) | Out-Null
$testArguments = @()
if ($Category) { $testArguments += "--category=$Category" }
if ($Name) { $testArguments += "--name=$Name" }
if ($Seed) { $testArguments += "--seed=$Seed" }
$testArguments += "--results-json=$resultsPath"
$fixtureEnvironment = @{
    APEX_TEST_CRASH_DUMP=(Join-Path $runDir 'native-crash.dmp')
    APEX_TEST_VST3_PATH=$fixtureBundle
    APEX_TEST_VST3_MONO_PATH=$monoFixtureBundle
    APEX_TEST_VST3_FAULT_PATH=$faultFixtureBundle
    APEX_TEST_VST3_STATE_PATH=$stateFixtureBundle
    APEX_TEST_VST3_AUTOMATION_PATH=$automationFixtureBundle
    APEX_TEST_VST3_DENSE_E2B_PATH=$denseE2BFixtureBundle
    APEX_TEST_PLUGIN_WORKER_PATH=$exePath
}
$previousEnvironment = @{}
$testExitCode = 2
$resultStatus = 'INCOMPLETE'
$resultsError = $null
$runnerTimedOut = $false
$counts = $null
$stopwatch = [Diagnostics.Stopwatch]::StartNew()
try {
    foreach ($key in $fixtureEnvironment.Keys) {
        $previousEnvironment[$key] = [Environment]::GetEnvironmentVariable($key,'Process')
        [Environment]::SetEnvironmentVariable($key,$fixtureEnvironment[$key],'Process')
    }
    $quotedArguments = ($testArguments | ForEach-Object { '"' + $_.Replace('"','\"') + '"' }) -join ' '
    Write-Host "[test] Running APEXTests $Configuration; timeout: $RunnerTimeoutMinutes minutes; logs: $runDir"
    # Source-contract tests resolve Source/ relative to the application root.
    # Executable and plugin fixture paths are already absolute; using the EXE
    # directory here falsely reports missing source in a complete checkout.
    $process = Start-Process -FilePath $exePath -ArgumentList $quotedArguments -WorkingDirectory $repositoryRoot -PassThru -WindowStyle Hidden -RedirectStandardOutput $stdoutPath -RedirectStandardError $stderrPath
    # Keep the native handle open until the exit code has been read, including
    # for a runner that exits before Start-Process returns.
    $null = $process.Handle
    if (-not $process.WaitForExit([int]($RunnerTimeoutMinutes * 60 * 1000))) {
        $runnerTimedOut = $true
        # The process can exit between WaitForExit and Kill. Preserve evidence either way.
        if (-not $process.HasExited) {
            try { $process.Kill() }
            catch { if (-not $process.HasExited) { throw } }
        }
        $process.WaitForExit()
        throw "Test runner exceeded its $RunnerTimeoutMinutes-minute limit; results remain incomplete."
    }
    $process.WaitForExit()
    if ($null -eq $process.ExitCode) { throw 'Test process did not expose an exit code.' }
    $testExitCode = [int]$process.ExitCode
    $counts = Read-ApexTestResults -Path $resultsPath -Configuration $Configuration
    $ultra=$null; $fallback=$null
    if ($testExitCode -eq 0 -and $counts.assertionsFailed -eq 0) {
        $graphEvidence = Assert-ApexPredictiveGraphEvidence -StdoutPath $stdoutPath -Category $Category -Name $Name
        $ultraSelected = if ($Name) { $Name -eq 'playlist.pitch.startup.graph.multiclip.cached.ultra.stress' } else { (-not $Category) -or $Category -eq 'APEX.Arrangement' }
        if ($ultraSelected) {
            Test-ApexUltraQualification
            $ultraRows = @([IO.File]::ReadLines($stdoutPath) | Where-Object { $_.StartsWith('[PLAYLIST-ULTRA-CACHED]',[StringComparison]::Ordinal) })
            $ultra = Get-ApexUltraQualification -Lines $ultraRows -Configuration $Configuration
            $ultraPath = Join-Path $runDir 'playlist-ultra-qualification.json'
            [IO.File]::WriteAllText($ultraPath,($ultra | ConvertTo-Json -Depth 8),(New-Object Text.UTF8Encoding($false)))
            if ($ultra.invalid -or -not $ultra.complete) { throw 'Ultra qualification rejected missing or inconsistent evidence.' }
            Write-Host "[PLAYLIST-V18-QUALIFICATION] status=$($ultra.status) configuration=$Configuration cells=$($ultra.observedCells)/48 matched_timing=$($ultra.routes[3].timingPassingCells)/12 matched_ready_timing=$($ultra.routes[3].timingAndReadinessPassingCells)/12 production_authorized=$($ultra.productionAuthorized)"
        }
        $fallbackSelected = if ($Name) { $Name -eq 'playlist.pitch.startup.graph.multiclip.cached.absolute.fallback' } else { (-not $Category) -or $Category -eq 'APEX.Arrangement' }
        if ($fallbackSelected) {
            if (-not $ultraSelected) { Test-ApexUltraQualification }
            $fallbackRows = @([IO.File]::ReadLines($stdoutPath) | Where-Object { $_.StartsWith('[PLAYLIST-ABSOLUTE-FALLBACK]',[StringComparison]::Ordinal) })
            $fallback = Get-ApexUltraQualification -Lines $fallbackRows -Configuration $Configuration -ForcedFallback
            $fallbackPath = Join-Path $runDir 'playlist-fallback-qualification.json'
            [IO.File]::WriteAllText($fallbackPath,($fallback | ConvertTo-Json -Depth 8),(New-Object Text.UTF8Encoding($false)))
            if ($fallback.invalid -or -not $fallback.complete) { throw 'Absolute fallback qualification rejected missing or inconsistent evidence.' }
            Write-Host "[PLAYLIST-V19-FALLBACK-QUALIFICATION] status=$($fallback.status) configuration=$Configuration cells=$($fallback.observedCells)/48 natural_timing=$($fallback.routes[1].timingPassingCells)/12 partial_timing=$($fallback.routes[2].timingPassingCells)/12 all_fallback_timing=$($fallback.routes[3].timingPassingCells)/12 production_authorized=$($fallback.productionAuthorized)"
        }
        $stressRows = @($graphEvidence.legacy)
        if ($stressRows.Count -gt 0) {
            Test-ApexPlaylistReadinessClassifier
            $readiness = Get-ApexPlaylistReadiness -Rows $stressRows -Configuration $Configuration
            if (-not $readiness.completeStressEvidence) { throw 'Readiness classifier rejected validated stress evidence.' }
            $readinessPath = Join-Path $runDir 'playlist-readiness.json'
            [IO.File]::WriteAllText($readinessPath,($readiness | ConvertTo-Json -Depth 8),(New-Object Text.UTF8Encoding($false)))
            Write-Host "[PLAYLIST-READINESS] status=$($readiness.status) configuration=$Configuration cells=$($readiness.observedCells) natural_timing=$($readiness.naturalTimingPass) fallback_timing=$($readiness.fallbackTimingPass) production_authorized=$($readiness.productionAuthorized)"
        }
        if ($graphEvidence.extended.Count -gt 0 -or $graphEvidence.allocation.Count -gt 0) {
            Test-ApexPlaylistReleaseQualification
            $qualification = Get-ApexPlaylistReleaseQualification -ExtendedRows $graphEvidence.extended -AllocationRows $graphEvidence.allocation -Configuration $Configuration
            if ($qualification.extendedEvidenceInvalid -or $qualification.allocationEvidenceInvalid -or ($graphEvidence.extended.Count -gt 0 -and -not $qualification.extendedEvidenceComplete) -or ($graphEvidence.allocation.Count -gt 0 -and -not $qualification.allocationEvidenceComplete)) {
                throw "Release qualification rejected strict-validated evidence."
            }
            $qualificationPath = Join-Path $runDir "playlist-release-qualification.json"
            [IO.File]::WriteAllText($qualificationPath,($qualification | ConvertTo-Json -Depth 8),(New-Object Text.UTF8Encoding($false)))
            Write-Host "[PLAYLIST-V17-QUALIFICATION] status=$($qualification.status) configuration=$Configuration extended_cells=$($qualification.extendedCells) natural_pass=$($qualification.naturalPassingCells)/12 boundary_pass=$($qualification.naturalBoundaryPassingCells)/12 fallback_pass=$($qualification.fallbackPassingCells)/12 allocation_cells=$($qualification.allocationCells) dirty_callbacks=$($qualification.dirtyCallbacks) audited_callbacks=$($qualification.auditedCallbacks) production_authorized=$($qualification.productionAuthorized)"
        }
    }
    if (-not $Name -and -not $Category) {
        Test-ApexPlaylistActivationGate
        $suitePassed = $testExitCode -eq 0 -and $counts.assertionsFailed -eq 0
        $a = @(); $d = @()
        if ($suitePassed) { $a=@($graphEvidence.continuousAllocation); $d=@($graphEvidence.dynamic) }
        $gate = Get-ApexPlaylistActivationGate -Configuration $Configuration -FullSuite $true -TestsPassed $suitePassed -Ultra $ultra -Fallback $fallback -Allocation $a -Dynamic $d
        $gatePath = Join-Path $runDir 'playlist-activation-gate-v19.json'
        [IO.File]::WriteAllText($gatePath,($gate | ConvertTo-Json -Depth 8),(New-Object Text.UTF8Encoding($false)))
        Write-Host "[PLAYLIST-V19-ACTIVATION-GATE] status=$($gate.status) configuration=$Configuration blockers=$($gate.blockers.Count) allocation_cells=$($gate.allocationCells) dirty=$($gate.dirtyCallbacks) dynamic_cells=$($gate.dynamicCells) production_authorized=$($gate.productionAuthorized)"
    }
    $resultStatus = if ($testExitCode -eq 0 -and $counts.assertionsFailed -eq 0) { 'PASS' } else { 'FAILED' }
}
catch { $resultsError = [string]$_; Write-Warning $resultsError }
finally {
    foreach ($key in $previousEnvironment.Keys) { [Environment]::SetEnvironmentVariable($key,$previousEnvironment[$key],'Process') }
    $stopwatch.Stop()
}
# A missing/invalid result file must never produce a successful CI exit.
if ($resultStatus -ne 'PASS' -and $testExitCode -eq 0) { $testExitCode = 2 }
if ($resultsPath -ne (Join-Path $runDir 'results.json') -and (Test-Path -LiteralPath $resultsPath -PathType Leaf)) {
    Copy-Item -LiteralPath $resultsPath -Destination (Join-Path $runDir 'results.json')
}
function Get-ApexSourceIdentity([string]$Directory) {
    $commit = (@(& git -C $Directory rev-parse HEAD 2>$null) -join '').Trim()
    $ok = $LASTEXITCODE -eq 0 -and $commit -match '^[0-9a-f]{40}$'
    $status = @(& git -C $Directory status --porcelain 2>$null)
    [pscustomobject]@{commit=$(if($ok){$commit}else{'0000000000000000000000000000000000000000'});dirty=(!$ok -or $LASTEXITCODE -ne 0 -or $status.Count -gt 0)}
}
$outerIdentity = Get-ApexSourceIdentity $outerRoot
$coreIdentity = Get-ApexSourceIdentity $repositoryRoot
$seedInt = [long]0
if ($Seed) { $seedInt = if ($Seed -match '^0[xX]') { [Convert]::ToInt64($Seed.Substring(2),16) } else { [long]$Seed } }
[IO.File]::WriteAllText((Join-Path $runDir 'run-status.json'),([ordered]@{status=$resultStatus;error=$resultsError;runnerTimedOut=$runnerTimedOut;runnerTimeoutMinutes=$RunnerTimeoutMinutes} | ConvertTo-Json),(New-Object Text.UTF8Encoding($false)))
$artifacts = @()
foreach ($leaf in @('stdout.txt','stderr.txt','results.json','run-status.json','native-crash.dmp','playlist-readiness.json','playlist-release-qualification.json','playlist-ultra-qualification.json','playlist-fallback-qualification.json','playlist-activation-gate-v19.json')) {
    $path = Join-Path $runDir $leaf
    if (Test-Path -LiteralPath $path -PathType Leaf) {
        $artifacts += [ordered]@{path=$leaf;bytes=[long](Get-Item -LiteralPath $path).Length;sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash}
    }
}
$manifest = [ordered]@{
    schemaVersion=1; evidenceGrade='diagnostic'; runId=$runId; suiteId=$suiteId
    source=[ordered]@{outerCommit=$outerIdentity.commit;outerDirty=$outerIdentity.dirty;applicationCommit=$coreIdentity.commit;applicationDirty=$coreIdentity.dirty}
    build=[ordered]@{configuration=$Configuration;platform='x64';toolset='v145';binarySha256=(Get-FileHash -LiteralPath $exePath -Algorithm SHA256).Hash}
    dependencies=[ordered]@{juceVersion=[string]$contractData.juce.version}
    environment=[ordered]@{os=[Environment]::OSVersion.VersionString;cpu=$env:PROCESSOR_IDENTIFIER;powerMode='not measured';locale=[Globalization.CultureInfo]::CurrentCulture.Name}
    execution=[ordered]@{command=@('APEXTests.exe')+$testArguments;startedUtc=$startUtc.ToString('o');seed=$seedInt;exitCode=$testExitCode;durationMs=$stopwatch.ElapsedMilliseconds}
    results=$counts
    artifacts=$artifacts
}
$temporaryManifest = Join-Path $runDir 'manifest.json.tmp'
[IO.File]::WriteAllText($temporaryManifest,($manifest | ConvertTo-Json -Depth 10),(New-Object Text.UTF8Encoding($false)))
Move-Item -LiteralPath $temporaryManifest -Destination (Join-Path $runDir 'manifest.json')
foreach ($log in @($stdoutPath,$stderrPath)) {
    if (Test-Path -LiteralPath $log) { Get-Content -LiteralPath $log -Tail 25 | Write-Host }
}
# Surface only known numeric benchmark records; raw stdout is authoritative.
if (Test-Path -LiteralPath $stdoutPath -PathType Leaf) {
    try {
        $perfPattern = '^\[PLAYLIST-PERF\] path=(legacy|segmented) tracks=(1|8) block=(64|128|256|512) callbacks=256 rate=44100 p50_us=[0-9]+[.,][0-9]+ p95_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ max_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ failures=[0-9]+\z'
        $perfRows = @(Select-String -LiteralPath $stdoutPath -Pattern $perfPattern -CaseSensitive -ErrorAction Stop | ForEach-Object { $_.Line })
        if ($perfRows.Count -gt 0) {
            Write-Host "[PLAYLIST-PERF-EVIDENCE] rows=$($perfRows.Count) configuration=$Configuration"
            $perfRows | Select-Object -First 16 | ForEach-Object { Write-Host $_ }
            if ($perfRows.Count -ne 16) {
                Write-Warning "Expected 16 Playlist performance rows; inspect the preserved stdout."
            }
        }
    }
    catch { Write-Warning "Could not summarize Playlist performance evidence; inspect preserved stdout." }
    # Bounded, allowlisted diagnostic records; never print arbitrary stdout.
    try {
        $diagnosticPatterns = @(
            @{ Name='ABSOLUTE-FALLBACK'; Max=48; Pattern='^\[PLAYLIST-ABSOLUTE-FALLBACK\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[0123] workers=(0|2) active=(4|8) adaptive=[01] observed=[0-9]+ deferred=[0-9]+ expired=[0-9]+ estimate_max_us=[0-9]+[.,][0-9]+ callbacks=(576|288|144) loops=24 captures=[0-9]+ submitted=[0-9]+ jobs=[0-9]+ ready=[0-9]+ missed=[0-9]+ hits=[0-9]+ rejected=[0-9]+ startups=[0-9]+ prepare_failures=[0-9]+ budget_us=[0-9]+[.,][0-9]+ boundary_overruns=[0-9]+ overruns=[0-9]+ callback_max_us=[0-9]+[.,][0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ worker_total_us=[0-9]+[.,][0-9]+ schedule_lag_max_us=[0-9]+[.,][0-9]+ owner_max_us=[0-9]+[.,][0-9]+ owner_p99_us=[0-9]+[.,][0-9]+ scheduler_max_us=[0-9]+[.,][0-9]+ owner_overruns=[0-9]+ absolute_misses=[0-9]+ boundary_misses=[0-9]+ steady_misses=[0-9]+ max_consecutive_misses=[0-9]+ elapsed_paced_us=[0-9]+[.,][0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+ forced_blocks=[0-9]+ forced=[0-9]+ forced_ready=[0-9]+ natural_misses=[0-9]+ forced_owner_overruns=[0-9]+ forced_absolute_misses=[0-9]+ forced_owner_max_us=[0-9]+[.,][0-9]+\z' }
            @{ Name='PRODUCTION-SHADOW'; Max=3; Pattern='^\[PLAYLIST-PRODUCTION-SHADOW\] tracks=(8|32|64) callbacks=48 calls=[0-9]+ startups=[0-9]+ startup_samples=[0-9]+ disabled_callbacks=1 scope_failures=[0-9]+\z' }
            @{ Name='DYNAMIC-DIRECT'; Max=36; Pattern='^\[PLAYLIST-DYNAMIC-DIRECT\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[012] callbacks=(192|96|48) edits=3 submitted=[0-9]+ worker_jobs=[0-9]+ hits=[0-9]+ rejected=[0-9]+ missed=[0-9]+ late=[0-9]+ direct_hits=[0-9]+ direct_rejects=[0-9]+ parameter_rejects=[0-9]+ epoch_rejects=[0-9]+ compared=[0-9]+ worker_max_us=[0-9]+[.,][0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ gate_max_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='CONTINUOUS-DIRECT-ALLOC'; Max=48; Pattern='^\[PLAYLIST-CONTINUOUS-DIRECT-ALLOC\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[0123] callbacks=(144|72|36) loops=6 captures=[0-9]+ submitted=[0-9]+ jobs=[0-9]+ recycled=[0-9]+ late=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ direct_hits=[0-9]+ direct_rejects=[0-9]+ missed=[0-9]+ active=[0-9]+ control_clean=[0-9]+ control_positive=[0-9]+ capture_blocks=[0-9]+ boundary_blocks=[0-9]+ fallback_blocks=[0-9]+ startup_blocks=[0-9]+ steady_blocks=[0-9]+ dirty_capture=[0-9]+ dirty_boundary=[0-9]+ dirty_fallback=[0-9]+ dirty_startup=[0-9]+ dirty_steady=[0-9]+ dirty_dispatch=[0-9]+ dirty_scheduler=[0-9]+ dirty_overlap=[0-9]+ dirty=[0-9]+ clean=[0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='PRIMED-CACHED'; Max=36; Pattern='^\[PLAYLIST-PRIMED-CACHED\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[012] workers=(0|2) active=(4|8) adaptive=[01] observed=[0-9]+ deferred=[0-9]+ expired=[0-9]+ estimate_max_us=[0-9]+[.,][0-9]+ callbacks=(144|72|36) loops=6 captures=[0-9]+ submitted=[0-9]+ jobs=[0-9]+ ready=[0-9]+ missed=[0-9]+ hits=[0-9]+ rejected=[0-9]+ startups=[0-9]+ prepare_failures=[0-9]+ budget_us=[0-9]+[.,][0-9]+ boundary_overruns=[0-9]+ overruns=[0-9]+ callback_max_us=[0-9]+[.,][0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ worker_total_us=[0-9]+[.,][0-9]+ schedule_lag_max_us=[0-9]+[.,][0-9]+ owner_max_us=[0-9]+[.,][0-9]+ owner_p99_us=[0-9]+[.,][0-9]+ scheduler_max_us=[0-9]+[.,][0-9]+ owner_overruns=[0-9]+ absolute_misses=[0-9]+ boundary_misses=[0-9]+ steady_misses=[0-9]+ max_consecutive_misses=[0-9]+ elapsed_paced_us=[0-9]+[.,][0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+ primed=[0-9]+ initial_hits=[0-9]+ initial_rejects=[0-9]+ initial_prepare_us=[0-9]+[.,][0-9]+ preflight_us=[0-9]+[.,][0-9]+\z' }
            @{ Name='RESIDUAL-STAGES'; Max=144; Pattern='^\[PLAYLIST-RESIDUAL-STAGES\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[012] kind=[0-3] blocks=[0-9]+ overruns=[0-9]+ absolute_misses=[0-9]+ startups=[0-9]+ worst_index_plus_one=[0-9]+ owner_us=[0-9]+[.,][0-9]+ graph_us=[0-9]+[.,][0-9]+ read_us=[0-9]+[.,][0-9]+ reset_us=[0-9]+[.,][0-9]+ startup_us=[0-9]+[.,][0-9]+ independent_us=[0-9]+[.,][0-9]+ fallback_us=[0-9]+[.,][0-9]+ click_us=[0-9]+[.,][0-9]+ master_us=[0-9]+[.,][0-9]+ monitor_us=[0-9]+[.,][0-9]+\z' }
            @{ Name='ULTRA-CACHED'; Max=48; Pattern='^\[PLAYLIST-ULTRA-CACHED\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[0123] workers=(0|2|4|8) active=(4|8) adaptive=[01] observed=[0-9]+ deferred=[0-9]+ expired=[0-9]+ estimate_max_us=[0-9]+[.,][0-9]+ callbacks=(576|288|144) loops=24 captures=[0-9]+ submitted=[0-9]+ jobs=[0-9]+ ready=[0-9]+ missed=[0-9]+ hits=[0-9]+ rejected=[0-9]+ startups=[0-9]+ prepare_failures=[0-9]+ budget_us=[0-9]+[.,][0-9]+ boundary_overruns=[0-9]+ overruns=[0-9]+ callback_max_us=[0-9]+[.,][0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ worker_total_us=[0-9]+[.,][0-9]+ schedule_lag_max_us=[0-9]+[.,][0-9]+ owner_max_us=[0-9]+[.,][0-9]+ owner_p99_us=[0-9]+[.,][0-9]+ scheduler_max_us=[0-9]+[.,][0-9]+ owner_overruns=[0-9]+ absolute_misses=[0-9]+ boundary_misses=[0-9]+ steady_misses=[0-9]+ max_consecutive_misses=[0-9]+ elapsed_paced_us=[0-9]+[.,][0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='ADAPTIVE-CACHED'; Max=48; Pattern='^\[PLAYLIST-ADAPTIVE-CACHED\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[0123] workers=(0|2) active=(4|8) adaptive=[01] observed=[0-9]+ deferred=[0-9]+ expired=[0-9]+ estimate_max_us=[0-9]+[.,][0-9]+ callbacks=(144|72|36) loops=6 captures=[0-9]+ submitted=[0-9]+ jobs=[0-9]+ ready=[0-9]+ missed=[0-9]+ hits=[0-9]+ rejected=[0-9]+ startups=[0-9]+ prepare_failures=[0-9]+ budget_us=[0-9]+[.,][0-9]+ boundary_overruns=[0-9]+ overruns=[0-9]+ callback_max_us=[0-9]+[.,][0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ worker_total_us=[0-9]+[.,][0-9]+ schedule_lag_max_us=[0-9]+[.,][0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='STARTUP-ATTRIBUTION'; Max=36; Pattern='^\[PLAYLIST-STARTUP-ATTRIBUTION\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[012] callbacks=96 period_us=[0-9]+[.,][0-9]+ elapsed_us=[0-9]+[.,][0-9]+ schedule_lag_max_us=[0-9]+[.,][0-9]+ boundary_graph_us=[0-9]+[.,][0-9]+ boundary_click_us=[0-9]+[.,][0-9]+ boundary_master_us=[0-9]+[.,][0-9]+ boundary_monitor_us=[0-9]+[.,][0-9]+ startup_graph_max_us=[0-9]+[.,][0-9]+ steady_graph_max_us=[0-9]+[.,][0-9]+\z' }
            @{ Name='DIRECT-CACHED-PCM'; Max=12; Pattern='^\[PLAYLIST-DIRECT-CACHED-PCM\] block=(64|256) mode=[01] route=[012] callbacks=48 captures=[0-9]+ prepared=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ direct_hits=[0-9]+ direct_rejects=[0-9]+ boundary_us=[0-9]+[.,][0-9]+ prepare_max_us=[0-9]+[.,][0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='CACHED-RECYCLE'; Max=36; Pattern='^\[PLAYLIST-CACHED-RECYCLE\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[012] callbacks=(144|72|36) loops=6 captures=[0-9]+ submitted=[0-9]+ jobs=[0-9]+ recycled=[0-9]+ late=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ direct_hits=[0-9]+ direct_rejects=[0-9]+ missed=[0-9]+ active=[0-9]+ budget_us=[0-9]+[.,][0-9]+ boundary_overruns=[0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ gate_max_us=[0-9]+[.,][0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='PARALLEL-CACHED'; Max=48; Pattern='^\[PLAYLIST-PARALLEL-CACHED\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[0123] workers=(0|1|2|4|8) active=(4|8) callbacks=(144|72|36) loops=6 captures=[0-9]+ submitted=[0-9]+ jobs=[0-9]+ ready=[0-9]+ missed=[0-9]+ hits=[0-9]+ rejected=[0-9]+ startups=[0-9]+ prepare_failures=[0-9]+ budget_us=[0-9]+[.,][0-9]+ boundary_overruns=[0-9]+ overruns=[0-9]+ callback_max_us=[0-9]+[.,][0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ worker_total_us=[0-9]+[.,][0-9]+ schedule_lag_max_us=[0-9]+[.,][0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='CACHED-ALLOC'; Max=12; Pattern='^\[PLAYLIST-CACHED-ALLOC\] block=(64|256) mode=[01] route=[012] callbacks=48 captures=[0-9]+ prepared=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ attempts=[0-9]+ commits=[0-9]+ aborts=[0-9]+ shadow=[0-9]+ validated=[0-9]+ cached=[0-9]+ control_clean=0 control_positive=2 capture_blocks=1 boundary_blocks=1 startup_blocks=[0-9]+ steady_blocks=[0-9]+ dirty_capture=[0-9]+ dirty_boundary=[0-9]+ dirty_startup=[0-9]+ dirty_steady=[0-9]+ dirty=[0-9]+ clean=[0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='CACHED-BOUNDARY'; Max=12; Pattern='^\[PLAYLIST-CACHED-BOUNDARY\] block=(64|256) mode=[01] route=[012] callbacks=48 captures=[0-9]+ prepared=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ attempts=[0-9]+ commits=[0-9]+ aborts=[0-9]+ shadow=[0-9]+ validated=[0-9]+ cached=[0-9]+ boundary_us=[0-9]+[.,][0-9]+ prepare_max_us=[0-9]+[.,][0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='ADAPTIVE-GROUP'; Max=12; Pattern='^\[PLAYLIST-ADAPTIVE-GROUP\] block=(64|256) mode=[01] route=[012] callbacks=48 admitted=(0|2|4|8) captures=[0-9]+ prepared=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ attempts=[0-9]+ commits=[0-9]+ aborts=[0-9]+ shadow=[0-9]+ validated=[0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='ATOMIC-RECYCLE'; Max=12; Pattern='^\[PLAYLIST-ATOMIC-RECYCLE\] block=(64|256) mode=[01] route=[012] callbacks=(144|36) loops=6 captures=[0-9]+ submitted=[0-9]+ jobs=[0-9]+ recycled=[0-9]+ late=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ attempts=[0-9]+ commits=[0-9]+ aborts=[0-9]+ shadow=[0-9]+ validated=[0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ gate_max_us=[0-9]+[.,][0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='ATOMIC-GRAPH'; Max=12; Pattern='^\[PLAYLIST-ATOMIC-GRAPH\] block=(64|256) mode=[01] route=[012] callbacks=48 captures=[0-9]+ prepared=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ attempts=[0-9]+ commits=[0-9]+ aborts=[0-9]+ shadow=[0-9]+ validated=[0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='EXTENDED-STRESS'; Max=36; Pattern='^\[PLAYLIST-EXTENDED-STRESS\] rate=(44100|48000) block=(64|128|256) mode=[01] route=[012] callbacks=96 tracks=64 active=(4|8) captures=[0-9]+ submitted=[0-9]+ completed=[0-9]+ ready=[0-9]+ missed=[0-9]+ late=[0-9]+ overlap=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ compared=[0-9]+ worker_max_us=[0-9]+[.,][0-9]+ boundary_us=[0-9]+[.,][0-9]+ startup_other_max_us=[0-9]+[.,][0-9]+ steady_max_us=[0-9]+[.,][0-9]+ p50_us=[0-9]+[.,][0-9]+ p95_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ startup_blocks=[0-9]+ startup_over=[0-9]+ steady_over=[0-9]+ budget_us=[0-9]+[.,][0-9]+ gate_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='STRESS64'; Max=12; Pattern='^\[PLAYLIST-STRESS64\] block=(64|256) mode=[01] route=[012] callbacks=96 tracks=64 active=(4|8) captures=[0-9]+ submitted=[0-9]+ completed=[0-9]+ ready=[0-9]+ missed=[0-9]+ late=[0-9]+ overlap=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ compared=[0-9]+ worker_max_us=[0-9]+[.,][0-9]+ boundary_us=[0-9]+[.,][0-9]+ startup_other_max_us=[0-9]+[.,][0-9]+ steady_max_us=[0-9]+[.,][0-9]+ p50_us=[0-9]+[.,][0-9]+ p95_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ startup_blocks=[0-9]+ startup_over=[0-9]+ steady_over=[0-9]+ budget_us=[0-9]+[.,][0-9]+ gate_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='REUSABLE-GROUP'; Max=12; Pattern='^\[PLAYLIST-REUSABLE-GROUP\] block=(64|256) mode=[01] route=[012] callbacks=12 accepted=[0-9]+ stale=[0-9]+ missing=[0-9]+ cancelled=[0-9]+ blocked=[0-9]+ old=[0-9]+ replay=[0-9]+ swaps=[0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='ATOMIC-GROUP'; Max=12; Pattern='^\[PLAYLIST-ATOMIC-GROUP\] block=(64|256) mode=[01] route=[012] callbacks=4 prepared=[0-9]+ published=[0-9]+ swaps=[0-9]+ accepted=[0-9]+ stale=[0-9]+ missing=[0-9]+ replay=[0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='MULTICLIP-CONCURRENT'; Max=12; Pattern='^\[PLAYLIST-MULTICLIP-CONCURRENT\] block=(64|256) mode=[01] route=[012] callbacks=48 captures=[0-9]+ submitted=[0-9]+ completed=[0-9]+ ready=[0-9]+ missed=[0-9]+ late=[0-9]+ overlap=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ compared=[0-9]+ worker_max_us=[0-9]+[.,][0-9]+ boundary_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ gate_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='MULTICLIP-POOL'; Max=12; Pattern='^\[PLAYLIST-MULTICLIP-POOL\] block=(64|256) mode=[01] route=[012] callbacks=48 captures=[0-9]+ prepared=[0-9]+ hits=[0-9]+ rejected=[0-9]+ duplicates=[0-9]+ overflow=[0-9]+ startups=[0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='DYNAMIC-INVALIDATION'; Max=12; Pattern='^\[PLAYLIST-DYNAMIC-INVALIDATION\] block=(64|256) mode=[01] route=[012] callbacks=(192|48) edits=3 submitted=[0-9]+ worker_jobs=[0-9]+ hits=[0-9]+ rejected=[0-9]+ missed=[0-9]+ late=[0-9]+ compared=[0-9]+ worker_max_us=[0-9]+[.,][0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ gate_max_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='CONTINUOUS-REFILL'; Max=12; Pattern='^\[PLAYLIST-CONTINUOUS-REFILL\] block=(64|256) mode=[01] route=[012] callbacks=(144|36) loops=6 submitted=[0-9]+ worker_jobs=[0-9]+ recycled=[0-9]+ hits=[0-9]+ missed=[0-9]+ late=[0-9]+ overlap=[0-9]+ startups=[0-9]+ compared=[0-9]+ worker_max_us=[0-9]+[.,][0-9]+ boundary_max_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ max_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='ASYNC-GRAPH'; Max=12; Pattern='^\[PLAYLIST-ASYNC-GRAPH\] block=(64|256) mode=[01] route=[012] callbacks=48 captures=[0-9]+ ready=[0-9]+ missed=[0-9]+ hits=[0-9]+ rejected=[0-9]+ overlap=[0-9]+ startups=[0-9]+ compared=[0-9]+ prepare_us=[0-9]+[.,][0-9]+ boundary_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='PREPARED-GRAPH'; Max=12; Pattern='^\[PLAYLIST-PREPARED-GRAPH\] block=(64|256) mode=[01] route=[012] callbacks=48 captures=[0-9]+ hits=[0-9]+ rejected=[0-9]+ followups=[0-9]+ startups=[0-9]+ compared=[0-9]+ prepare_us=[0-9]+[.,][0-9]+ attempt_us=[0-9]+[.,][0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='NATIVE-PIPELINE'; Max=8; Pattern='^\[PLAYLIST-NATIVE-PIPELINE\] rate=(44100|48000) block=(64|256) reverse=[01] scheduled=[0-9]+ prepared=[0-9]+ published=[0-9]+ hits=[0-9]+ stale_before=[0-9]+ stale_during=[0-9]+ stale_acquire=[0-9]+ missing=[0-9]+ compared=[0-9]+ worker_max_us=[0-9]+[.,][0-9]+ acquire_max_us=[0-9]+[.,][0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='IMMUTABLE-PREROLL'; Max=16; Pattern='^\[PLAYLIST-IMMUTABLE-PREROLL\] rate=(44100|48000) block=(64|256) reverse=[01] mode=[01] pre_roll=[0-9]+ read_compared=[0-9]+ pcm_compared=[0-9]+ padded=[0-9]+ stale=1 max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='NATIVE-DISCOVERY'; Max=3; Pattern='^\[PLAYLIST-NATIVE-DISCOVERY\] tracks=(8|32|64) callbacks=48 calls=[0-9]+ matched=[0-9]+ startups=[0-9]+ overflow=[0-9]+ failures=[0-9]+\z' }
            @{ Name='NATIVE-POOL'; Max=2; Pattern='^\[PLAYLIST-NATIVE-POOL\] rate=(44100|48000) slots=2 prepared=[0-9]+ blocked=[0-9]+ compared=[0-9]+ inline_bytes=[0-9]+ setup_us=[0-9]+[.,][0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='LIVE-SHADOW'; Max=6; Pattern='^\[PLAYLIST-LIVE-SHADOW\] tracks=(8|32|64) block=(64|256) callbacks=48 compared=[0-9]+ predictions=[0-9]+ admitted=[0-9]+ resource_blocked=[0-9]+ wraps=[0-9]+ valid=[0-9]+ stale=[0-9]+ unplanned=[0-9]+ startups=[0-9]+ wrap_startups=[0-9]+ shadow_max_us=[0-9]+[.,][0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='ADAPTIVE-SCHEDULE'; Max=3; Pattern='^\[PLAYLIST-ADAPTIVE-SCHEDULE\] tracks=(8|32|64) ready=[0-9]+ expired=[0-9]+ insufficient=[0-9]+ deferred=[0-9]+ windows=[0-9]+ failures=[0-9]+\z' }
            @{ Name='ADAPTIVE-COST'; Max=8; Pattern='^\[PLAYLIST-ADAPTIVE-COST\] rate=(44100|48000) mode=[0-3] prepared=[0-9]+ max_us=[0-9]+[.,][0-9]+ estimate_us=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='WORKER-QUEUE'; Max=1; Pattern='^\[PLAYLIST-WORKER-QUEUE\] submitted=[0-9]+ received=[0-9]+ failures=[0-9]+\z' }
            @{ Name='WORKER-DSP'; Max=8; Pattern='^\[PLAYLIST-WORKER-DSP\] rate=(44100|48000) mode=[0-3] admitted=[0-9]+ rejected=[0-9]+ discarded=[0-9]+ published=[0-9]+ acquired=[0-9]+ missing=[0-9]+ compared=[0-9]+ prep_max_us=[0-9]+[.,][0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='HANDOFF'; Max=1; Pattern='^\[PLAYLIST-HANDOFF\] published=[0-9]+ acquired=[0-9]+ stale=[0-9]+ compared=[0-9]+ failures=[0-9]+\z' }
            @{ Name='HANDOFF-DSP'; Max=8; Pattern='^\[PLAYLIST-HANDOFF-DSP\] rate=(44100|48000) mode=[0-3] transfers=[0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='PREDICTIVE-LOOP'; Max=16; Pattern='^\[PLAYLIST-PREDICTIVE-LOOP\] rate=(44100|48000) block=(64|256) mode=[0-3] callbacks=48 compared=[0-9]+ hits=[0-9]+ stale=[0-9]+ missing=[0-9]+ prepared=[0-9]+ old_overruns=[0-9]+ new_overruns=[0-9]+ prep_overruns=[0-9]+ hit_overruns=[0-9]+ old_p99_us=[0-9]+[.,][0-9]+ new_p99_us=[0-9]+[.,][0-9]+ old_hit_max_us=[0-9]+[.,][0-9]+ new_hit_max_us=[0-9]+[.,][0-9]+ old_wrap_max_us=[0-9]+[.,][0-9]+ new_wrap_max_us=[0-9]+[.,][0-9]+ prep_max_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='PREPARED-SEEK'; Max=16; Pattern='^\[PLAYLIST-PREPARED-SEEK\] rate=(44100|48000) block=(64|256) mode=[0-3] callbacks=48 compared=[0-9]+ seeks=[0-9]+ samples=[0-9]+ legacy_total_us=[0-9]+[.,][0-9]+ reuse_total_us=[0-9]+[.,][0-9]+ legacy_seek_us=[0-9]+[.,][0-9]+ reuse_seek_us=[0-9]+[.,][0-9]+ prepared_us=[0-9]+[.,][0-9]+ prepared_calls=[0-9]+ legacy_start_max_us=[0-9]+[.,][0-9]+ prepared_start_max_us=[0-9]+[.,][0-9]+ prepared_work_max_us=[0-9]+[.,][0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='SEEK-PROOF'; Max=16; Pattern='^\[PLAYLIST-SEEK-PROOF\] rate=(44100|48000) block=(64|256) mode=[0-3] callbacks=48 compared=[0-9]+ seeks=[0-9]+ samples=[0-9]+ legacy_total_us=[0-9]+[.,][0-9]+ reuse_total_us=[0-9]+[.,][0-9]+ legacy_seek_us=[0-9]+[.,][0-9]+ reuse_seek_us=[0-9]+[.,][0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='ACTIVE-STAGES'; Max=12; Pattern='^\[PLAYLIST-ACTIVE-STAGES\] tracks=8 block=(64|256) mode=(identity|pitch|stretch|vocal|resample|percussion) callbacks=192 independent_calls=[0-9]+ fallback_calls=[0-9]+ startup_calls=[0-9]+ startup_samples=[0-9]+ independent_resets=[0-9]+ reset_total_us=[0-9]+[.,][0-9]+ input_total_us=[0-9]+[.,][0-9]+ independent_total_us=[0-9]+[.,][0-9]+ startup_total_us=[0-9]+[.,][0-9]+ fallback_total_us=[0-9]+[.,][0-9]+ independent_max_us=[0-9]+[.,][0-9]+ fallback_max_us=[0-9]+[.,][0-9]+ worst_callback_us=[0-9]+[.,][0-9]+ worst_reset_us=[0-9]+[.,][0-9]+ worst_input_us=[0-9]+[.,][0-9]+ worst_independent_us=[0-9]+[.,][0-9]+ worst_startup_us=[0-9]+[.,][0-9]+ worst_fallback_us=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='ACTIVE-TAIL'; Max=12; Pattern='^\[PLAYLIST-ACTIVE-TAIL\] tracks=8 block=(64|256) mode=(identity|pitch|stretch|vocal|resample|percussion) callbacks=192 p50_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ max_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ zero_pos_overruns=[0-9]+ other_pos_overruns=[0-9]+ worst_index=[0-9]+ worst_pos=[0-9]+ failures=[0-9]+\z' }
            @{ Name='MIXED-DSP'; Max=14; Pattern='^\[PLAYLIST-MIXED-DSP\] tracks=(8|32|64) block=(64|256|512) callbacks=96 mode=(legacy|reuse) compared=[0-9]+ p50_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='MIXED-RESET'; Max=14; Pattern='^\[PLAYLIST-MIXED-RESET\] tracks=(8|32|64) block=(64|256|512) callbacks=24 mode=(legacy|reuse) requests=[0-9]+ skipped=[0-9]+ failures=[0-9]+\z' }
            @{ Name='ACTIVE-RESET'; Max=1; Pattern='^\[PLAYLIST-ACTIVE-RESET\] cells=4 phases=32 compared=[0-9]+ requests=[0-9]+ skipped=[0-9]+ max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='RESET-QUALIFY'; Max=4; Pattern='^\[PLAYLIST-RESET-QUALIFY\] tracks=32 block=64 callbacks=192 mode=(reuse|legacy) order=(AB|BA) p50_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ max_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ pcm_compared=[01] max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='RESET-REUSE'; Max=4; Pattern='^\[PLAYLIST-RESET-REUSE\] tracks=32 block=64 callbacks=96 mode=(reuse|legacy) order=(AB|BA) requests=[0-9]+ skipped=[0-9]+ p50_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ pcm_compared=[01] max_delta=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='GRAPH-SUBSTAGES'; Max=1; Pattern='^\[PLAYLIST-GRAPH-SUBSTAGES\] tracks=32 block=64 callbacks=96 resets=[0-9]+ reset_callbacks=[0-9]+ steady_callbacks=[0-9]+ reset_callback_mean_us=[0-9]+[.,][0-9]+ steady_callback_mean_us=[0-9]+[.,][0-9]+ reset_mean_per_callback_us=[0-9]+[.,][0-9]+ route_mean_us=[0-9]+[.,][0-9]+ clip_mean_us=[0-9]+[.,][0-9]+ routes=[0-9]+ renders=[0-9]+ failures=[0-9]+\z' }
            @{ Name='DENSE-TAIL'; Max=6; Pattern='^\[PLAYLIST-DENSE-TAIL\] tracks=(16|32) block=(64|256|512) callbacks=64 total_p95_us=[0-9]+[.,][0-9]+ total_max_us=[0-9]+[.,][0-9]+ graph_p95_us=[0-9]+[.,][0-9]+ graph_at_total_max_us=[0-9]+[.,][0-9]+ overruns=[0-9]+\z' }
            @{ Name='DENSE-LOOKUP'; Max=1; Pattern='^\[PLAYLIST-DENSE-LOOKUP\] tracks=32 clips=[0-9]+ rounds=256 matched=[0-9]+ lookup_per_graph_us=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='DENSE-STAGES'; Max=6; Pattern='^\[PLAYLIST-DENSE-STAGES\] tracks=(16|32) block=(64|256|512) callbacks=64 segments=[0-9]+ click_mean_us=[0-9]+[.,][0-9]+ graph_guards_mean_us=[0-9]+[.,][0-9]+ master_sum_mean_us=[0-9]+[.,][0-9]+ monitor_mean_us=[0-9]+[.,][0-9]+ residual_mean_us=-?[0-9]+[.,][0-9]+ total_mean_us=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='CONTROLLED-PUBLICATION'; Max=1; Pattern='^\[PLAYLIST-CONTROLLED-PUBLICATION\] rounds=32 forced=[0-9]+ writes=[0-9]+ compared=[0-9]+ max_delta=[0-9]+[.,][0-9]+ publication_failures=[0-9]+ pcm_failures=[0-9]+\z' }
            @{ Name='DENSE-STRESS'; Max=6; Pattern='^\[PLAYLIST-DENSE-STRESS\] tracks=(16|32) block=(64|256|512) callbacks=128 segments=[0-9]+ p50_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ max_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ failures=[0-9]+ nonfinite=[0-9]+ peak=[0-9]+[.,][0-9]+\z' }
            @{ Name='FANOUT-PAIRED'; Max=3; Pattern='^\[PLAYLIST-FANOUT-PAIRED\] sources=(8|32|128) edges=(32|128|512) trials=8 repeats=64 legacy_visits=[0-9]+ indexed_visits=[0-9]+ legacy_median_us=[0-9]+[.,][0-9]+ indexed_median_us=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='CACHE-ORACLE'; Max=1; Pattern='^\[PLAYLIST-CACHE-ORACLE\] warmup=256 stable_blocks=8 baseline_max_delta=[0-9]+[.,][0-9]+ finite=[01]\z' }
            @{ Name='CACHE-PCM'; Max=1; Pattern='^\[PLAYLIST-CACHE-PCM\] settled_samples=16384 max_delta=[0-9]+[.,][0-9]+ sign_failures=[0-9]+\z' }
            @{ Name='CACHE-STRESS'; Max=1; Pattern='^\[PLAYLIST-CACHE-STRESS\] rounds=128 writes=512 callbacks=256 overlap=[0-9]+ contended_p99_us=[0-9]+[.,][0-9]+ contended_max_us=[0-9]+[.,][0-9]+ settled_p99_us=[0-9]+[.,][0-9]+ settled_max_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ contended_overruns=[0-9]+ settled_overruns=[0-9]+ publication_failures=[0-9]+ pcm_failures=[0-9]+\z' }
            @{ Name='CACHE-CONCURRENT'; Max=1; Pattern='^\[PLAYLIST-CACHE-CONCURRENT\] rounds=72 operations=6 retained_reader=1\z' }
            @{ Name='STAGES'; Max=8; Pattern='^\[PLAYLIST-STAGES\] tracks=(1|8) block=(64|128|256|512) callbacks=64 segments=[0-9]+ click_mean_us=[0-9]+[.,][0-9]+ graph_guards_mean_us=[0-9]+[.,][0-9]+ master_sum_mean_us=[0-9]+[.,][0-9]+ monitor_mean_us=[0-9]+[.,][0-9]+ residual_mean_us=-?[0-9]+[.,][0-9]+ total_mean_us=[0-9]+[.,][0-9]+ failures=[0-9]+\z' }
            @{ Name='MATCHED'; Max=40; Pattern='^\[PLAYLIST-MATCHED\] path=(legacy|segmented) order=(AB|BA) tracks=(1|8|32) block=(64|128|256|512) callbacks=64 segments_per_callback=1 rate=44100 p50_us=[0-9]+[.,][0-9]+ p95_us=[0-9]+[.,][0-9]+ p99_us=[0-9]+[.,][0-9]+ max_us=[0-9]+[.,][0-9]+ budget_us=[0-9]+[.,][0-9]+ overruns=[0-9]+ failures=[0-9]+ pcm_compared=[01] pcm_max_delta=[0-9]+[.,][0-9]+\z' }
            @{ Name='ALLOC-CONTROL'; Max=1; Pattern='^\[PLAYLIST-ALLOC-CONTROL\] (clean_dirty=[0-9]+ positive_dirty=[0-9]+ expected=2|unavailable=JUCE_ENABLE_ALLOCATION_HOOKS)\z' }
            @{ Name='ALLOC'; Max=56; Pattern='^\[PLAYLIST-ALLOC\] mode=(wrap|no_wrap) path=(legacy|segmented)( order=(AB|BA))? tracks=(1|8|32) block=(64|128|256|512) callbacks=32 dirty_callbacks=[0-9]+ clean_callbacks=[0-9]+ scope=juce_new_delete_current_thread\z' }
        )
        foreach ($diagnostic in $diagnosticPatterns) {
            $rows = @(Select-String -LiteralPath $stdoutPath -Pattern $diagnostic.Pattern -CaseSensitive -ErrorAction Stop | ForEach-Object { $_.Line })
            if ($rows.Count -gt 0) {
                Write-Host "[PLAYLIST-$($diagnostic.Name)-EVIDENCE] rows=$($rows.Count) configuration=$Configuration"
                $rows | Select-Object -First $diagnostic.Max | ForEach-Object { Write-Host $_ }
                if ($rows.Count -ne $diagnostic.Max) {
                    Write-Warning "Unexpected Playlist $($diagnostic.Name) row count; inspect preserved stdout."
                }
            }
        }
    }
    catch { Write-Warning "Could not summarize Playlist diagnostics; inspect preserved stdout." }
}
Write-Host "[evidence] $resultStatus : $runDir"
if ($resultStatus -eq 'PASS') {
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'validate_test_evidence.ps1') -Manifest (Join-Path $runDir 'manifest.json')
    if ($LASTEXITCODE -ne 0) { exit 1 }
    Write-Host "[PASS] APEXTests ${Configuration}: $($counts.assertionsPassed) passed assertions, $($counts.assertionsFailed) failed."
    exit 0
}
exit $(if ($testExitCode -ne 0) { $testExitCode } else { 1 })
