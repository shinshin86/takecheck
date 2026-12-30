import {spawnSync} from 'node:child_process'
import fs from 'node:fs'
import assert from 'node:assert/strict'
const cli=process.argv[2]??'build/takecheck'
const input='fixtures/reference.mp4'
function metrics({inference,load_ms,queue_ms,resources}){
 const {footprint_bytes,peak_footprint_bytes,metal_allocated_bytes}=resources
 return {inference,load_ms,queue_ms,resources:{footprint_bytes,peak_footprint_bytes,metal_allocated_bytes}}
}
for(const [key,args] of Object.entries({analyze:['analyze',input,'--refresh'],verify:['verify',input,'--prompt','fixtures/red.txt','--refresh'],cached:['verify',input,'--prompt','fixtures/red.txt']})){
 const results=[]
 for(let n=-1;n<20;n++){
  const start=performance.now()
  const r=spawnSync(cli,[...args,'--json'],{encoding:'utf8'})
  if(r.status){results.push({failure:r.status});console.error(r.stdout.slice(0,400));continue}
  const d=JSON.parse(r.stdout).data
  for(const file of Object.values(d.artifacts))assert(fs.statSync(file).size>0)
  for(const c of d.checks??[])for(const f of c.evidence)assert(fs.statSync(f.path).size)
  const elapsed=performance.now()-start
  if(n>=0)results.push({elapsed,hit:d.cache_hit,verdict:d.verdict,calls:d.calls.map(metrics),lookup:d.timings.lookup_ms})
  console.error(key,n,elapsed)
 }
 const times=results.filter(r=>!r.failure).map(r=>r.elapsed).sort((a,b)=>a-b)
 console.log(JSON.stringify({key,n:times.length,fail:results.filter(r=>r.failure).length,median:(times[9]+times[10])/2,p95:times[18],max:times.at(-1),results}))
}
