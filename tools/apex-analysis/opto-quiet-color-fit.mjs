// Stage 131: reproducible low-level harmonic fit; offline only.
// Run: node tools/apex-analysis/opto-quiet-color-fit.mjs
import fs from 'node:fs';
import assert from 'node:assert/strict';
const url=new URL('../../research/la2a-silver/evidence/stage126_1/level_compare_selected.json',import.meta.url);
const source=JSON.parse(fs.readFileSync(url,'utf8').replace(/^\uFEFF/,''));
const rows=source.map(x=>({...x,db:-Number(x.case.match(/m(\d+)db/)[1])}))
  .filter(x=>x.db>=-40&&x.db<=-18).sort((a,b)=>a.db-b.db);
const train=rows.filter(x=>[-40,-24,-20].includes(x.db));
const gain=db=>10**(db/20);
const db=x=>20*Math.log10(Math.max(1e-15,Math.abs(x)));
const fit=(key,power,factor)=>{
  let num=0,den=0;
  for(const x of train){const z=gain(x.db)**power/factor;num+=z*gain(x[key]);den+=z*z;}
  // Negative sign is a candidate convention, NOT recovered target phase.
  return -num/den;
};
const a=fit('sh2',1,2),b=fit('sh3',2,4);
const measure=(A,fn)=>{
  const n=4096,acc=[0,0,0,0];let dc=0;
  for(let i=0;i<n;i++){
    const q=2*Math.PI*i/n,y=fn(A*Math.sin(q));dc+=y/n;
    for(let k=1;k<=3;k++)acc[k]+=2*y*(k%2?Math.sin(k*q):Math.cos(k*q))/n;
  }
  return {h2:db(acc[2]/acc[1]),h3:db(acc[3]/acc[1]),gainDb:db(acc[1]/A),dc};
};
const results=rows.map(x=>{
  const m=measure(gain(x.db),v=>v+a*v*v+b*v*v*v);
  return {inputDbfs:x.db,split:train.includes(x)?'fit':'held-out',
    silverH2:x.sh2,apexH2:x.ah2,candidateH2:+m.h2.toFixed(3),
    silverH3:x.sh3,apexH3:x.ah3,candidateH3:+m.h3.toFixed(3),
    fundamentalChangeDb:+m.gainDb.toFixed(6),dc:m.dc};
});
const held=results.filter(x=>x.split==='held-out');
const score=(rr,kind)=>{
  let e=0;for(const x of rr)for(const h of ['H2','H3'])
    e+=(gain(x[kind+h])-gain(x['silver'+h]))**2;
  return Math.sqrt(e/(2*rr.length));
};
assert.equal(train.length,3);assert.equal(held.length,2);
for(const x of held){
  assert.ok(Math.abs(x.candidateH2-x.silverH2)<0.5);
  assert.ok(Math.abs(x.fundamentalChangeDb)<0.01);
}
const baseline=score(held,'apex'),candidate=score(held,'candidate');
assert.ok(candidate<baseline);
console.log(JSON.stringify({schema:'apex.stage131.quiet-color/1',scope:'isolated memoryless polynomial; PR0, 1kHz, -40..-18 dBFS only',a,b,results,heldOut:{baseline,candidate},limitations:['sign assumption; no target phase at these levels','H3 worse at -30 dBFS','DC offset; no full chain, frequency, vocal, alias or transition validation','historical baseline; no new plugin render','not production-enabled']},null,2));
