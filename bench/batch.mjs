import {spawnSync} from 'node:child_process'
import {setTimeout as sleep} from 'node:timers/promises'
import {strict as assert} from 'node:assert'
const cli=process.argv[2]??'build/takecheck'
function run(...args){
 const r=spawnSync(cli,[...args,'--json'],{encoding:'utf8',maxBuffer:50e6})
 const j=JSON.parse(r.stdout);if(![0,7].includes(r.status))throw Error(JSON.stringify(j.error))
 return j.data
}
if(run('daemon','status').running)throw Error('Use an idle, isolated TAKECHECK_HOME for cold start measurements')
const start=performance.now()
const results=run('verify','fixtures/batch','--prompt','fixtures/red.txt','--refresh')
const elapsed=performance.now()-start
const workers=results.results.flatMap(r=>r.calls??[])
const pid=workers[0].pid
const series=workers.map(c=>c.resources.footprint_bytes)
const n=series.length
const slope=series.reduce((v,y,i)=>v+y*(i-(n-1)/2),0)/(n*(n*n-1)/12)
const reuse=run('verify','fixtures/batch','--prompt','fixtures/red.txt')
const report={elapsed,failed:results.failed,count:results.results.length,repeat_hits:reuse.cache_hits,repeat_ms:reuse.total_ms,needs_review:results.needs_review,correct:results.results.filter((v,i)=>v.verdict===(i%2?'mismatch':'match')).length,worker_count:new Set(workers.map(c=>c.pid)).size,worker_calls:n,peak_footprint:Math.max(...workers.map(c=>c.resources.peak_footprint_bytes)),peak_metal:Math.max(...workers.map(c=>c.resources.metal_allocated_bytes)),first:series[0],last:series.at(-1),bytes_per_call:slope,load_ms:workers[0].load_ms,verdicts:results.results.map(r=>r.verdict)}
console.log(JSON.stringify(report))
let gone=false
while(performance.now()-start-elapsed<70000){
 try{process.kill(pid,0)}catch{gone=true;break}
 await sleep(500)
}
console.log(JSON.stringify({gone,seconds_after_last:(performance.now()-start-elapsed)/1000}))
assert.equal(results.results.length,20)
assert.equal(results.failed,0)
assert.equal(reuse.cache_hits,20)
assert(gone)
