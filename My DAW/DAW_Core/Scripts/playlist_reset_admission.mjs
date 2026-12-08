// APEX Playlist V12.13.1. Read-only evidence gate; never enables playback.
// Usage: node playlist_reset_admission.mjs focused.log full.log
// Supply complete, independently verified Release job logs from the SAME commit.
// This parser does not authenticate GitHub provenance or qualify device playback.
import {readFileSync} from "node:fs";
function qualifyRelease(log) {
  const problems = [], timing = [], budget = 64e6 / 44100, target = budget * 0.70;
  const lines = log.split(/\r?\n/).map(s => s.trimEnd());
  function records(name, count, keys) {
    const prefix = `[PLAYLIST-${name}] `;
    const header = `[PLAYLIST-${name}-EVIDENCE] rows=${count} configuration=Release`;
    if (lines.filter(s => s.endsWith(header)).length !== 1) problems.push(`${name}: missing or duplicate Release evidence header`);
    const rows = lines.filter(s => s.includes(prefix)).map(s => s.slice(s.indexOf(prefix)+prefix.length));
    if (rows.length !== count) problems.push(`${name}: expected ${count} rows, found ${rows.length}`);
    return rows.flatMap(row => {
      const pairs = row.split(" ").map(s => s.split("="));
      if (pairs.length !== keys.length || pairs.some((p,i) => p.length !== 2 || p[0] !== keys[i])) {
        problems.push(`${name}: malformed record`); return [];
      }
      return [Object.fromEntries(pairs)];
    });
  }
  function number(row, key, integer = false) {
    const s = row[key];
    if (!(integer ? /^\d+$/ : /^\d+(?:[.,]\d+)?$/).test(s ?? "")) {
      problems.push(`invalid ${key}`); return NaN;
    }
    const n = Number(s.replace(",", "."));
    if (!Number.isFinite(n) || (integer && !Number.isSafeInteger(n))) {
      problems.push(`invalid ${key}`); return NaN;
    }
    return n;
  }
  function exact(row,key,want) { if(number(row,key,true)!==want) problems.push(`${key}: expected ${want}`); }
  if (lines.filter(s => /\[PASS\] APEXTests Release: [1-9][0-9]* passed assertions, 0 failed\.$/.test(s)).length !== 1)
    problems.push("missing or duplicate successful Release suite result");
  for (const row of records("ACTIVE-RESET",1,["cells","phases","compared","requests","skipped","max_delta","failures"])) {
    for (const [key,want] of Object.entries({cells:4,phases:32,compared:245760,requests:288,skipped:192,failures:0})) exact(row,key,want);
    if(number(row,"max_delta")>1e-5) problems.push("active PCM mismatch");
  }
  // The active unit test proves the primitive; the full graph must also
  // demonstrate that the opt-in actually reaches and skips redundant resets.
  const resetPairs=new Map();
  for(const row of records("RESET-REUSE",4,["tracks","block","callbacks","mode","order","requests","skipped","p50_us","p99_us","overruns","pcm_compared","max_delta","failures"])) {
    for(const [key,want] of Object.entries({tracks:32,block:64,callbacks:96,failures:0})) exact(row,key,want);
    if(!["legacy","reuse"].includes(row.mode)||!["AB","BA"].includes(row.order)) {problems.push("invalid reset mode/order");continue;}
    const id=`${row.order}/${row.mode}`;
    if(resetPairs.has(id))problems.push(`duplicate reset pair ${id}`);
    const requests=number(row,"requests",true),skipped=number(row,"skipped",true);
    if(!(requests>0 && skipped<=requests && (row.mode==="reuse"?skipped>0:skipped===0)))problems.push(`${id}: invalid reset counts`);
    const p50=number(row,"p50_us"),p99=number(row,"p99_us"),overruns=number(row,"overruns",true);
    if(!(p50>0 && p99>=p50 && overruns<=96))problems.push(`${id}: invalid profiled timing`);
    exact(row,"pcm_compared",Number(id==="AB/reuse"||id==="BA/legacy"));
    if(number(row,"max_delta")>1e-5)problems.push(`${id}: profiled PCM mismatch`);
    resetPairs.set(id,{requests,skipped});
  }
  for(const order of ["AB","BA"]) {
    const legacy=resetPairs.get(`${order}/legacy`),reuse=resetPairs.get(`${order}/reuse`);
    if(!legacy||!reuse)problems.push(`missing reset pair ${order}`);
    else if(legacy.requests!==reuse.requests)problems.push(`${order}: reset workload differs`);
  }
  const pairs = new Map();
  for (const row of records("RESET-QUALIFY",4,["tracks","block","callbacks","mode","order","p50_us","p99_us","max_us","overruns","pcm_compared","max_delta","failures"])) {
    for(const [key,want] of Object.entries({tracks:32,block:64,callbacks:192,failures:0})) exact(row,key,want);
    if (!["legacy","reuse"].includes(row.mode) || !["AB","BA"].includes(row.order)) { problems.push("invalid mode/order"); continue; }
    const id = `${row.order}/${row.mode}`;
    if (pairs.has(id)) problems.push(`duplicate ${id}`);
    const p50=number(row,"p50_us"),p99=number(row,"p99_us"),max=number(row,"max_us"),overruns=number(row,"overruns",true);
    if (!(p50>0 && p50<=p99 && p99<=max && overruns<=192)) problems.push(`${id}: inconsistent timing`);
    exact(row,"pcm_compared",Number(id==="AB/reuse" || id==="BA/legacy"));
    if(number(row,"max_delta")>1e-5) problems.push(`${id}: PCM mismatch`);
    if(row.mode==="reuse" && !(overruns===0 && max<=budget && p99<=target)) problems.push(`${id}: deadline or margin not satisfied`);
    pairs.set(id,{p50,p99,max,overruns});
  }
  for(const order of ["AB","BA"]) {
    const legacy=pairs.get(`${order}/legacy`),reuse=pairs.get(`${order}/reuse`);
    if(!legacy||!reuse) {problems.push(`missing pair ${order}`);continue;}
    if(!(reuse.p99<legacy.p99 && reuse.p50<=legacy.p50)) problems.push(`${order}: paired improvement not demonstrated`);
    timing.push({order,legacy,reuse,p99ReductionPercent:100*(1-reuse.p99/legacy.p99)});
  }
  return {status:problems.length?"HOLD":"QA_CANDIDATE",budgetUs:budget,targetUs:target,problems,timing,resetEvidence:Object.fromEntries(resetPairs)};
}
function qualifyPair(focused,full) {
  const a=qualifyRelease(focused),b=qualifyRelease(full);
  const distinct=focused.trim()!==full.trim();
  return {status:distinct&&a.status==="QA_CANDIDATE"&&b.status==="QA_CANDIDATE"?"QA_CANDIDATE":"HOLD",distinctLogs:distinct,focused:a,full:b,productionActivation:false};
}
function selfTest() {
  const active="[PLAYLIST-ACTIVE-RESET] cells=4 phases=32 compared=245760 requests=288 skipped=192 max_delta=0.000000000 failures=0";
  const row=(mode,order,comp)=>`[PLAYLIST-RESET-QUALIFY] tracks=32 block=64 callbacks=192 mode=${mode} order=${order} p50_us=${mode==="reuse"?600:1300}.000 p99_us=${mode==="reuse"?900:1700}.000 max_us=${mode==="reuse"?950:1800}.000 overruns=${mode==="reuse"?0:10} pcm_compared=${comp} max_delta=0.000000000 failures=0`;
  const resetRow=(mode,order,comp)=>`[PLAYLIST-RESET-REUSE] tracks=32 block=64 callbacks=96 mode=${mode} order=${order} requests=1024 skipped=${mode==="reuse"?992:0} p50_us=600.000 p99_us=900.000 overruns=0 pcm_compared=${comp} max_delta=0.000000000 failures=0`;
  const good=["[PLAYLIST-RESET-REUSE-EVIDENCE] rows=4 configuration=Release",resetRow("legacy","AB",0),resetRow("reuse","AB",1),resetRow("reuse","BA",0),resetRow("legacy","BA",1),"[PLAYLIST-ACTIVE-RESET-EVIDENCE] rows=1 configuration=Release",active,"[PLAYLIST-RESET-QUALIFY-EVIDENCE] rows=4 configuration=Release",row("legacy","AB",0),row("reuse","AB",1),row("reuse","BA",0),row("legacy","BA",1),"[PASS] APEXTests Release: 123 passed assertions, 0 failed."].join("\n");
  const cases=[
    ["valid",good,"QA_CANDIDATE"],
    ["missing",good.replace(active,""),"HOLD"],
    ["duplicate",good+"\n"+row("reuse","AB",1),"HOLD"],
    ["debug",good.replaceAll("Release","Debug"),"HOLD"],
    ["wrong counts",good.replace("compared=245760","compared=245759"),"HOLD"],
    ["active mismatch",good.replace("max_delta=0.000000000","max_delta=0.000010001"),"HOLD"],
    ["overrun",good.replace("max_us=950.000 overruns=0","max_us=950.000 overruns=1"),"HOLD"],
    ["margin",good.replace("p99_us=900.000 max_us=950.000","p99_us=1100.000 max_us=1200.000"),"HOLD"],
    ["deadline max",good.replace("max_us=950.000","max_us=1500.000"),"HOLD"],
    ["no comparison",good.replace("pcm_compared=1","pcm_compared=0"),"HOLD"],
    ["NaN",good.replace("p99_us=900.000","p99_us=NaN"),"HOLD"],
    ["decimal comma",good.replaceAll(".000",",000"),"QA_CANDIDATE"],
    ["no improvement",good.replace("p50_us=1300.000 p99_us=1700.000 max_us=1800.000","p50_us=500.000 p99_us=800.000 max_us=850.000"),"HOLD"],
    ["bad suite",good.replace("0 failed.","1 failed."),"HOLD"],
    ["missing runtime reset row",good.replace(resetRow("reuse","AB",1),""),"HOLD"],
    ["no runtime skip",good.replace("skipped=992","skipped=0"),"HOLD"],
    ["legacy skips",good.replace("requests=1024 skipped=0","requests=1024 skipped=1"),"HOLD"],
    ["different workload",good.replace("requests=1024 skipped=992","requests=1025 skipped=992"),"HOLD"],
    ["runtime PCM mismatch",good.replace(resetRow("reuse","AB",1),resetRow("reuse","AB",1).replace("max_delta=0.000000000","max_delta=0.1")),"HOLD"],
    ["runtime duplicate",good+"\n"+resetRow("legacy","BA",1),"HOLD"]
  ];
  for(const [name,log,want] of cases) if(qualifyRelease(log).status!==want) throw Error(`self-test failed: ${name}`);
  if(qualifyPair(good,good).status!=="HOLD") throw Error("identical logs accepted");
  if(qualifyPair(good,good.replace("123 passed","124 passed")).status!=="QA_CANDIDATE") throw Error("valid pair rejected");
  return cases.length+2;
}
try {
  if(process.argv[2]==="--self-test" && process.argv.length===3) {
    console.log(JSON.stringify({syntheticSelfTestsPassed:selfTest()}));
  } else if(process.argv.length===4) {
    const result=qualifyPair(readFileSync(process.argv[2],"utf8"),readFileSync(process.argv[3],"utf8"));
    console.log(JSON.stringify(result,null,2));
    process.exitCode=result.status==="QA_CANDIDATE"?0:1;
  } else {
    console.error("Usage: node playlist_reset_admission.mjs focused.log full.log | --self-test");
    process.exitCode=2;
  }
} catch(e) { console.error(String(e)); process.exitCode=2; }
