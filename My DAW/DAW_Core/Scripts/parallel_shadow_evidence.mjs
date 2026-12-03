// Read-only diagnostic gate. Provide independently verified Focused/Full Release job logs from SAME commit.
// Does not authenticate source identity, authorize worker dispatch, or certify device deadlines.
import {readFileSync} from 'node:fs';
function qualify(log){
 const problems=[],timingHolds=[],bench=new Map(),pcm=new Map(),pairs=[];
 const lines=log.split(/\r?\n/).map(x=>x.trimEnd());
 const number=(s,int=false)=>{if(!(int?/^\d+$/:/^\d+(?:[.,]\d+)?$/).test(s??""))return NaN;const v=Number(s.replace(",","."));return Number.isFinite(v)&&(!int||Number.isSafeInteger(v))?v:NaN;};
 const read=(kind,count,keys)=>{
   const header=`[PARALLEL-SHADOW-${kind}-EVIDENCE] rows=${count} configuration=Release`;
   const prefix=`[PARALLEL-SHADOW-${kind}] `;
   const markers=lines.map((s,i)=>s.includes(`[PARALLEL-SHADOW-${kind}-EVIDENCE]`)?i:-1).filter(i=>i>=0);
   if(markers.length!==1||!lines[markers[0]].endsWith(header)){problems.push(`${kind}: invalid evidence header`);return [];}
   const at=markers[0];const rows=[];
   for(let i=1;i<=count;i++){const line=lines[at+i]??"";const offset=line.indexOf(prefix);if(offset<0){problems.push(`${kind}: missing row ${i}`);continue;}
      const fields=line.slice(offset+prefix.length).split(" ").map(s=>s.split("="));
      if(fields.length!==keys.length||fields.some((p,i)=>p.length!==2||p[0]!==keys[i])){problems.push(`${kind}: malformed row ${i}`);continue;}rows.push(Object.fromEntries(fields));}
   if((lines[at+count+1]??"").includes(prefix))problems.push(`${kind}: extra row`);
   return rows;
 };
 if(lines.filter(s=>/\[PASS\] APEXTests Release: [1-9][0-9]* passed assertions, 0 failed\.$/.test(s)).length!==1)problems.push("missing or duplicate successful Release suite");
 const key=r=>`${r.tracks}/${r.block}/${r.order}`;
 const validKey=r=>["8","32"].includes(r.tracks)&&["64","256"].includes(r.block)&&["AB","BA"].includes(r.order);
 for(const r of read("BENCH",16,["tracks","block","order","mode","callbacks","p50_us","p99_us","max_us","budget_us","overruns","failures"])){
    const id=`${key(r)}/${r.mode}`,budget=Number(r.block)*1e6/44100;
    if(!validKey(r)||!["on","off"].includes(r.mode)||bench.has(id)){problems.push(`invalid or duplicate ${id}`);continue;}
    const p50=number(r.p50_us),p99=number(r.p99_us),max=number(r.max_us),reported=number(r.budget_us),overruns=number(r.overruns,true);
    if(!(number(r.callbacks,true)===128&&number(r.failures,true)===0&&p50>0&&p50<=p99&&p99<=max&&Math.abs(reported-budget)<=0.000501&&overruns>=0&&overruns<=128&&(overruns===0?max<=budget+0.000501:max>=budget-0.000501)))problems.push(`${id}: invalid timing/counts`);
    if(!(overruns===0&&max<=budget&&p99<=budget*0.70))timingHolds.push(`${id}: nominal deadline or 30% margin not satisfied`);
    bench.set(id,{p50,p99,max,budget,overruns});
 }
 for(const r of read("PCM",8,["tracks","block","order","samples","max_delta","mismatches"])){
    const id=key(r);
    if(!validKey(r)||pcm.has(id)){problems.push(`invalid or duplicate PCM ${id}`);continue;}
    const n=number(r.samples,true),delta=number(r.max_delta);
    if(!(n===128*Number(r.block)*2&&number(r.mismatches,true)===0&&delta<=1e-6))problems.push(`${id}: PCM mismatch or incorrect count`);
    pcm.set(id,n);
 }
 for(const t of [8,32])for(const b of [64,256])for(const o of ["AB","BA"]){
    const id=`${t}/${b}/${o}`,off=bench.get(`${id}/off`),on=bench.get(`${id}/on`);
    if(!off||!on||!pcm.has(id)){problems.push(`${id}: incomplete pair`);continue;}
    pairs.push({tracks:t,block:b,order:o,off,on,p99DeltaUs:on.p99-off.p99,p99DeltaPercent:100*(on.p99/off.p99-1)});
 }
 const samples=[...pcm.values()].reduce((a,b)=>a+b,0);
 if(samples!==327680)problems.push("incorrect aggregate PCM count");
 return {status:problems.length?"HOLD":"EVIDENCE_COMPLETE",timing:problems.length||timingHolds.length?"HOLD":"DIAGNOSTIC_HEADROOM",productionActivation:false,samples,problems,timingHolds,pairs};
}
function qualifyPair(a,b){
 const focused=qualify(a),full=qualify(b);
 const distinct=a.trim()!==b.trim();
 const complete=distinct&&focused.status==="EVIDENCE_COMPLETE"&&full.status==="EVIDENCE_COMPLETE";
 return {status:complete?"EVIDENCE_COMPLETE":"HOLD",timing:complete&&focused.timing==="DIAGNOSTIC_HEADROOM"&&full.timing==="DIAGNOSTIC_HEADROOM"?"DIAGNOSTIC_HEADROOM":"HOLD",productionActivation:false,distinct,focused,full};
}
function selfTest(){
 const timing=[],pcm=[];
 for(const t of [8,32])for(const b of [64,256])for(const o of ["AB","BA"]){
   for(const m of ["off","on"])timing.push(`[PARALLEL-SHADOW-BENCH] tracks=${t} block=${b} order=${o} mode=${m} callbacks=128 p50_us=100.000 p99_us=200.000 max_us=300.000 budget_us=${(b*1e6/44100).toFixed(3)} overruns=0 failures=0`);
   pcm.push(`[PARALLEL-SHADOW-PCM] tracks=${t} block=${b} order=${o} samples=${128*b*2} max_delta=0.000000000 mismatches=0`);
 }
 const good=["[PARALLEL-SHADOW-BENCH-EVIDENCE] rows=16 configuration=Release",...timing,"[PARALLEL-SHADOW-PCM-EVIDENCE] rows=8 configuration=Release",...pcm,"[PASS] APEXTests Release: 123 passed assertions, 0 failed."].join("\n");
 const cases=[
 ["valid",good,"EVIDENCE_COMPLETE","DIAGNOSTIC_HEADROOM"],
 ["missing",good.replace(timing[0]+"\n",""),"HOLD","HOLD"],
 ["duplicate",good.replace(timing[1],timing[0]),"HOLD","HOLD"],
 ["extra",good.replace(timing[15],timing[15]+"\n"+timing[15]),"HOLD","HOLD"],
 ["debug",good.replaceAll("Release","Debug"),"HOLD","HOLD"],
 ["bad suite",good.replace("0 failed.","1 failed."),"HOLD","HOLD"],
 ["bad count",good.replace("callbacks=128","callbacks=127"),"HOLD","HOLD"],
 ["bad budget",good.replace("budget_us=1451.247","budget_us=1500.000"),"HOLD","HOLD"],
 ["unordered",good.replace("p99_us=200.000","p99_us=99.000"),"HOLD","HOLD"],
 ["NaN",good.replace("p99_us=200.000","p99_us=NaN"),"HOLD","HOLD"],
 ["overrun",good.replace("max_us=300.000","max_us=1600.000").replace("overruns=0","overruns=1"),"EVIDENCE_COMPLETE","HOLD"],
 ["margin",good.replace("p99_us=200.000 max_us=300.000","p99_us=1100.000 max_us=1200.000"),"EVIDENCE_COMPLETE","HOLD"],
 ["inconsistent overrun",good.replace("overruns=0","overruns=1"),"HOLD","HOLD"],
 ["wrong PCM",good.replace("samples=16384","samples=16383"),"HOLD","HOLD"],
 ["PCM delta",good.replace("max_delta=0.000000000","max_delta=0.000001001"),"HOLD","HOLD"],
 ["PCM mismatch",good.replace("mismatches=0","mismatches=1"),"HOLD","HOLD"],
 ["locale comma",good.replace(/(\d)\.(\d)/g,"$1,$2"),"EVIDENCE_COMPLETE","DIAGNOSTIC_HEADROOM"],
 ["timestamp prefix",good.split("\n").map(x=>"2026-12-03T19:00:00Z "+x).join("\n"),"EVIDENCE_COMPLETE","DIAGNOSTIC_HEADROOM"]
 ];
 for(const [name,log,status,headroom] of cases){const r=qualify(log);if(r.status!==status||r.timing!==headroom)throw Error(name+": "+JSON.stringify(r));}
 if(qualifyPair(good,good).status!=="HOLD")throw Error("duplicate pair");
 if(qualifyPair(good,good.replace("123 passed","124 passed")).status!=="EVIDENCE_COMPLETE")throw Error("valid pair");
 return cases.length+2;
}
try {
 if(process.argv.length===3&&process.argv[2]==='--self-test')console.log(JSON.stringify({syntheticSelfTestsPassed:selfTest()}));
 else if(process.argv.length===4){const r=qualifyPair(readFileSync(process.argv[2],'utf8'),readFileSync(process.argv[3],'utf8'));console.log(JSON.stringify(r,null,2));process.exitCode=r.status==='EVIDENCE_COMPLETE'&&r.timing==='DIAGNOSTIC_HEADROOM'?0:1;}
 else {console.error('Usage: node parallel_shadow_evidence.mjs focused.log full.log | --self-test');process.exitCode=2;}
} catch(e){console.error(String(e));process.exitCode=2;}
