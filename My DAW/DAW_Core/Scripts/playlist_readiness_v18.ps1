# V12.18.6: diagnostic qualification only; never a runtime activation token.
function Get-ApexUltraQualification {
    param([string[]]$Lines=@(),[string]$Configuration,[switch]$ForcedFallback)
    $fields=('rate block mode route workers active adaptive observed deferred expired estimate_max_us callbacks loops captures submitted jobs ready missed hits rejected startups prepare_failures budget_us boundary_overruns overruns callback_max_us boundary_max_us worker_total_us schedule_lag_max_us owner_max_us owner_p99_us scheduler_max_us owner_overruns absolute_misses boundary_misses steady_misses max_consecutive_misses elapsed_paced_us compared max_delta failures').Split(' ')
    $prefix='[PLAYLIST-ULTRA-CACHED]'
    if($ForcedFallback){$prefix='[PLAYLIST-ABSOLUTE-FALLBACK]';$fields+=('forced_blocks forced forced_ready natural_misses forced_owner_overruns forced_absolute_misses forced_owner_max_us').Split(' ')}
    $seen=@{};$cells=@();$invalid=$false
    foreach($line in $Lines) {
        if(-not $line.StartsWith($prefix,[StringComparison]::Ordinal)){continue}
        $parts=$line.Split(' ')
        if($parts.Count -ne ($fields.Count+1) -or $parts[0] -cne $prefix){$invalid=$true;break}
        $r=@{}
        for($i=0;$i -lt $fields.Count;++$i){
            $key=$fields[$i]
            $decimal=$key.EndsWith('_us') -or $key -eq 'max_delta'
            $pattern=if($decimal){'[0-9]+[.,][0-9]+'}else{'[0-9]+'}
            $m=[regex]::Match($parts[$i+1],'\A'+[regex]::Escape($key)+'=('+ $pattern +')\z')
            if(-not $m.Success){$invalid=$true;break}
            $v=0.0
            if(-not [double]::TryParse($m.Groups[1].Value.Replace(',','.'),[Globalization.NumberStyles]::AllowDecimalPoint,[Globalization.CultureInfo]::InvariantCulture,[ref]$v) -or [double]::IsInfinity($v) -or [double]::IsNaN($v) -or (-not $decimal -and $v -gt [int]::MaxValue)){$invalid=$true;break}
            $r[$key]=$v
        }
        if($invalid){break}
        $id="$($r.rate)/$($r.block)/$($r.mode)/$($r.route)"
        if($seen.ContainsKey($id) -or $r.rate -notin @(44100,48000) -or $r.block -notin @(64,128,256) -or $r.mode -notin @(0,1) -or $r.route -notin @(0,1,2,3)){$invalid=$true;break}
        $active=if($r.mode -eq 0){4}else{8}
        $workers=if($r.route -eq 0){0}elseif($r.route -eq 3 -and -not $ForcedFallback){$active}else{2}
        $adaptive=if($ForcedFallback){[int]($r.route -ne 0)}else{[int]($r.route -ge 2)}
        $cb=36864/$r.block
        $budget=$r.block*1000000.0/$r.rate
        $opportunities=if($r.route -eq 0){0}else{23*$active}
        $pcm=if($r.route -eq 0){0}else{73728}
        $captures=if($r.route -eq 0){0}else{$active}
        $ok=$r.active -eq $active -and $r.workers -eq $workers -and $r.adaptive -eq $adaptive -and $r.loops -eq 24 -and $r.callbacks -eq $cb -and $r.captures -eq $captures -and $r.compared -eq $pcm -and $r.max_delta -eq 0 -and $r.failures -eq 0 -and $r.prepare_failures -eq 0
        $ok=$ok -and $r.jobs -eq $r.submitted -and $r.submitted -le $opportunities -and $r.observed -le $r.jobs -and $r.expired -le $opportunities -and ($r.ready+$r.missed) -eq $opportunities -and ($r.hits+$r.rejected) -eq $r.ready -and $r.ready -le $r.jobs -and $r.startups -eq (24*$active-$r.hits)
        $ok=$ok -and [math]::Abs($r.budget_us-$budget) -le 0.002 -and $r.owner_overruns -ge $r.overruns -and $r.absolute_misses -ge $r.owner_overruns -and $r.absolute_misses -le $cb -and $r.boundary_overruns -le 23 -and $r.boundary_overruns -le $r.overruns -and $r.boundary_misses -le 23 -and $r.steady_misses -le ($cb-23) -and ($r.boundary_misses+$r.steady_misses) -eq $r.absolute_misses -and $r.max_consecutive_misses -le $r.absolute_misses
        $ok=$ok -and $r.owner_max_us -ge $r.callback_max_us -and $r.owner_max_us -ge $r.scheduler_max_us -and $r.owner_p99_us -le $r.owner_max_us -and $r.boundary_max_us -le $r.callback_max_us -and $r.callback_max_us -gt 0 -and $r.elapsed_paced_us -ge ($cb*$budget-2)
        if(-not $adaptive){$ok=$ok -and $r.deferred -eq 0 -and $r.expired -eq 0}
        if($ForcedFallback){
            $f=if($r.route -eq 2){11}elseif($r.route -eq 3){11*$active}else{0}
            $fb=if($r.route -ge 2){11}else{0}
            $ok=$ok -and $r.forced -eq $f -and $r.forced_blocks -eq $fb -and $r.forced_ready -le $f -and ($r.forced+$r.natural_misses) -eq $r.missed -and $r.forced_owner_overruns -le $r.forced_absolute_misses -and $r.forced_absolute_misses -le $fb -and $r.forced_absolute_misses -le $r.boundary_misses -and $r.forced_owner_overruns -le $r.owner_overruns -and $r.forced_owner_max_us -le $r.owner_max_us
        }
        if($r.route -eq 0){$ok=$ok -and $r.worker_total_us -eq 0}
        if(-not $ok){$invalid=$true;break}
        $seen[$id]=$true
        $cells += [pscustomobject][ordered]@{rate=[int]$r.rate;block=[int]$r.block;mode=[int]$r.mode;route=[int]$r.route;workers=[int]$workers;callbacks=[int]$cb;pcmCompared=[int]$pcm;budgetUs=$budget;ownerMaxUs=$r.owner_max_us;ownerP99Us=$r.owner_p99_us;schedulerMaxUs=$r.scheduler_max_us;absoluteMisses=[int]$r.absolute_misses;ownerOverruns=[int]$r.owner_overruns;workerMisses=[int]$r.missed;rejected=[int]$r.rejected;hits=[int]$r.hits;timingPass=($r.absolute_misses -eq 0 -and $r.owner_overruns -eq 0 -and $r.owner_max_us -le $budget);fullReadiness=($r.missed -eq 0 -and $r.rejected -eq 0)}
    }
    $complete=(-not $invalid) -and $seen.Count -eq 48
    $routes=@()
    foreach($route in @(0,1,2,3)){
        $rows=@($cells|Where-Object {$_.route -eq $route})
        $pass=@($rows|Where-Object {$_.timingPass}).Count
        $ready=@($rows|Where-Object {$_.timingPass -and $_.fullReadiness}).Count
        $routes += [pscustomobject]@{route=$route;cells=$rows.Count;timingPassingCells=$pass;timingAndReadinessPassingCells=$ready;allTimingPass=($complete -and $pass -eq 12);allTimingAndReadinessPass=($complete -and $ready -eq 12)}
    }
    $blockers=@('no_production_callback_integration','no_real_device_asio_deadline_evidence','no_continuous_direct_pcm_allocator_qualification','no_forced_fallback_absolute_deadline_matrix','no_dynamic_edit_direct_pcm_qualification')
    if(-not $complete){$blockers+='missing_or_invalid_ultra_stress'}
    if($ForcedFallback){
        if(-not $routes[1].allTimingAndReadinessPass){$blockers+='natural_dual_deadline_or_readiness_not_met'}
        if(-not $routes[2].allTimingPass -or -not $routes[3].allTimingPass){$blockers+='forced_fallback_deadline_not_met'}
    }elseif(-not $routes[3].allTimingAndReadinessPass){$blockers+='matched_worker_deadline_or_readiness_not_met'}
    if($Configuration -cne 'Release'){$blockers+='not_release_build'}
    [pscustomobject][ordered]@{schemaVersion=1;policy=$(if($ForcedFallback){'playlist-v12.19.5-fallback-diagnostic'}else{'playlist-v12.18.6-diagnostic'});configuration=$Configuration;status='BLOCKED';productionAuthorized=$false;complete=$complete;invalid=$invalid;observedCells=$seen.Count;routes=$routes;blockers=$blockers;cells=$cells}
}

function Test-ApexUltraQualification {
    $rows=@()
    foreach($rate in @(44100,48000)){foreach($block in @(64,128,256)){foreach($mode in @(0,1)){foreach($route in @(0,1,2,3)){
        $a=if($mode -eq 0){4}else{8};$w=if($route -eq 0){0}elseif($route -eq 3){$a}else{2}
        $cb=36864/$block;$b=$block*1000000.0/$rate
        $j=if($route -eq 0){0}else{23*$a};$p=if($route -eq 0){0}else{73728};$cap=if($route -eq 0){0}else{$a}
        $bs=$b.ToString('F3',[Globalization.CultureInfo]::InvariantCulture)
        $elapsed=(($cb*$b)+10).ToString('F3',[Globalization.CultureInfo]::InvariantCulture)
        $rows+="[PLAYLIST-ULTRA-CACHED] rate=$rate block=$block mode=$mode route=$route workers=$w active=$a adaptive=$([int]($route -ge 2)) observed=$j deferred=0 expired=0 estimate_max_us=3000.000 callbacks=$cb loops=24 captures=$cap submitted=$j jobs=$j ready=$j missed=0 hits=$j rejected=0 startups=$(24*$a-$j) prepare_failures=0 budget_us=$bs boundary_overruns=0 overruns=0 callback_max_us=100.000 boundary_max_us=90.000 worker_total_us=$j.000 schedule_lag_max_us=0.000 owner_max_us=110.000 owner_p99_us=100.000 scheduler_max_us=10.000 owner_overruns=0 absolute_misses=0 boundary_misses=0 steady_misses=0 max_consecutive_misses=0 elapsed_paced_us=$elapsed compared=$p max_delta=0.000000000 failures=0"
    }}}}
    $q=Get-ApexUltraQualification -Lines $rows -Configuration Release
    if(-not $q.complete -or -not $q.routes[3].allTimingAndReadinessPass -or $q.productionAuthorized){throw 'V18 clean control'}
    $q=Get-ApexUltraQualification -Lines $rows[0..46] -Configuration Release
    if($q.complete -or $q.productionAuthorized){throw 'V18 missing control'}
    $q=Get-ApexUltraQualification -Lines ($rows+$rows[0]) -Configuration Release
    if(-not $q.invalid){throw 'V18 duplicate control'}
    $bad=$rows.Clone();$bad[3]=$bad[3].Replace('max_delta=0.000000000','max_delta=0.000000001')
    if(-not (Get-ApexUltraQualification -Lines $bad -Configuration Release).invalid){throw 'V18 PCM control'}
    $bad=$rows.Clone();$bad[3]=$bad[3].Replace('absolute_misses=0','absolute_misses=1').Replace('steady_misses=0','steady_misses=1').Replace('max_consecutive_misses=0','max_consecutive_misses=1')
    $q=Get-ApexUltraQualification -Lines $bad -Configuration Release
    if(-not $q.complete -or $q.routes[3].allTimingPass -or $q.productionAuthorized){throw 'V18 absolute miss control'}
    $bad=$rows.Clone();$bad[3]=$bad[3].Replace('owner_max_us=110.000','owner_max_us=NaN')
    if(-not (Get-ApexUltraQualification -Lines $bad -Configuration Release).invalid){throw 'V18 nonfinite control'}
    $q=Get-ApexUltraQualification -Lines $rows -Configuration Debug
    if('not_release_build' -notin $q.blockers -or $q.productionAuthorized){throw 'V18 debug control'}
    Write-Host '[PLAYLIST-V18-QUALIFICATION-SELFTEST] controls=7/7'
    $fallback=@()
    foreach($line in $rows){
        $frow=$line.Replace('[PLAYLIST-ULTRA-CACHED]','[PLAYLIST-ABSOLUTE-FALLBACK]')
        $route=[int]([regex]::Match($line,' route=([0-3]) ').Groups[1].Value)
        $a=[int]([regex]::Match($line,' active=([48]) ').Groups[1].Value)
        $f=if($route -eq 2){11}elseif($route -eq 3){11*$a}else{0}
        $fb=if($route -ge 2){11}else{0}
        if($route -eq 1){$frow=$frow.Replace('adaptive=0','adaptive=1')}
        if($route -eq 3){$frow=$frow.Replace("workers=$a ",'workers=2 ')}
        if($f){$j=23*$a;$hit=$j-$f;$frow=$frow.Replace("ready=$j missed=0 hits=$j","ready=$hit missed=$f hits=$hit").Replace("startups=$a ","startups=$($a+$f) ")}
        $fallback+= "$frow forced_blocks=$fb forced=$f forced_ready=$f natural_misses=0 forced_owner_overruns=0 forced_absolute_misses=0 forced_owner_max_us=0.000"
    }
    $q=Get-ApexUltraQualification -Lines $fallback -Configuration Release -ForcedFallback
    if(-not $q.complete -or -not $q.routes[2].allTimingPass -or -not $q.routes[3].allTimingPass -or $q.productionAuthorized){throw 'V19.5 clean fallback control'}
    $bad=$fallback.Clone();$bad[2]=$bad[2].Replace('forced=11 ','forced=10 ')
    if(-not (Get-ApexUltraQualification -Lines $bad -Configuration Release -ForcedFallback).invalid){throw 'V19.5 missing forced refusal control'}
    Write-Host '[PLAYLIST-V19-FALLBACK-SELFTEST] controls=2/2'
}
