import {spawnSync} from 'node:child_process'
import fs from 'node:fs'
import assert from 'node:assert/strict'
const cli=process.argv[2]??'build/takecheck',v='fixtures/reference.mp4'
for(const [key,args] of Object.entries({info:['info',v],png:['frame',v,'123'],cached:['frame',v,'123'],overview:['overview',v,'--refresh'],scan:['scan',v,'--refresh']})){
 let times=[],peak=[],fail=0
 for(let n=-1;n<20;n++){
  const t=performance.now()
  let r=spawnSync('/usr/bin/time',['-l',cli,...args,'--json'],{encoding:'utf8'})
  if(r.status){console.error(r.stdout,r.stderr);fail++;continue}
  const j=JSON.parse(r.stdout).data
  if(j.path)assert(fs.statSync(j.path).size)
  const elapsed=performance.now()-t
  if(n>=0){times.push(elapsed);peak.push(+r.stderr.match(/(\d+)\s+peak memory footprint/)[1])}
  if(key==='png'&&n!==19)fs.unlinkSync(j.path)
 }
 times.sort((a,b)=>a-b)
 console.log(JSON.stringify({key,n:times.length,fail,median:(times[9]+times[10])/2,p95:times[18],max:times.at(-1),peak_bytes:Math.max(...peak)}))
}
