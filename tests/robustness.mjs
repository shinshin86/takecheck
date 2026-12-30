import {execFile,execFileSync,spawnSync,spawn} from 'node:child_process'
import {promisify} from 'node:util'
import {once} from 'node:events'
import fs from 'node:fs'
import path from 'node:path'
import assert from 'node:assert/strict'
const cli=process.argv[2]
const root=fs.mkdtempSync(path.join(path.dirname(cli),'isolated-'))
process.env.TAKECHECK_HOME=root
const run=(args,expected=0)=>{
 const r=spawnSync(cli,[...args,'--json'],{encoding:'utf8'})
 assert.equal(r.status,expected,r.stdout.slice(0,180)+r.stderr)
 const j=JSON.parse(r.stdout)
 return j.ok?j.data:j.error
}
const v='fixtures/turn.mp4',png=['frame',v,'113']
const calls=await Promise.all([...Array(6)].map(()=>promisify(execFile)(cli,[...png,'--json'])))
const outputs=calls.map(r=>JSON.parse(r.stdout).data)
assert.equal(outputs.filter(r=>!r.cache_hit).length,1)
const p=outputs[0].path,original=fs.readFileSync(p)
const corrupted=Buffer.from(original)
corrupted[100]^=1
fs.writeFileSync(p,corrupted)
assert.equal(run(png).cache_hit,false)
assert(fs.readFileSync(p).equals(original))
fs.writeFileSync(path.join(path.dirname(p),'index.json'),'{"broken":true}')
assert.equal(run(png).index_hit,false)
const firstScan=run(['scan',v])
const signals=fs.readFileSync(firstScan.path)
const cachedScan=run(['scan',v])
assert(cachedScan.index_hit && cachedScan.timings.regions_ms===0)
assert(Array.isArray(firstScan.regions) && firstScan.regions.length<=24)
assert.deepEqual(cachedScan.regions,firstScan.regions)
fs.writeFileSync(firstScan.path,'[]')
assert(run(png).index_hit)
assert.equal(run(['scan',v]).index_hit,false)
assert(fs.readFileSync(firstScan.path).equals(signals))
const exported=run(['scan',v,'--out',root+'/export'])
assert(fs.readFileSync(exported.path).equals(signals))
const tracked=run(['scan',v,'--track','--refresh','--out',root+'/export'])
assert(!tracked.cache_hit && tracked.complete)
assert.deepEqual(tracked.regions,firstScan.regions)
assert(tracked.timings.vision_setup_ms>=0 && tracked.timings.vision_first_ms>0)
assert.equal(typeof tracked.timings.vision_cpu_fallback,'boolean')
assert(tracked.timings.vision_total_ms>=tracked.timings.vision_first_ms)
assert.equal(tracked.keyframes[0],0)
assert.equal(tracked.keyframes.at(-1),tracked.frame_count-1)
assert(tracked.keyframes.length<=9 && tracked.keyframes.includes(75))
assert(tracked.events.some(e=>e.kind==='change' && e.frames[1]===75))
assert.equal(fs.readFileSync(tracked.overview).readUInt16BE(0),0xffd8)
const samples=JSON.parse(fs.readFileSync(tracked.tracking_path)).samples
assert.deepEqual(samples.map(s=>s.frame),tracked.sampled_frames)
assert(samples.length>2 && samples.every((s,i)=>s.ok && (!i || s.time_s>samples[i-1].time_s)))
const reuse=run(['scan',v,'--track'])
assert(reuse.cache_hit && reuse.overview!==tracked.overview)
assert.deepEqual(reuse.regions,firstScan.regions)
assert(fs.readFileSync(reuse.overview).equals(fs.readFileSync(tracked.overview)))
fs.writeFileSync(reuse.tracking_path,'{}')
const rebuilt=run(['scan',v,'--track'])
assert(!rebuilt.cache_hit && rebuilt.index_hit)
assert.deepEqual(rebuilt.keyframes,tracked.keyframes)
assert.equal(run(['scan',v,'--track','--range','0:1'],2).code,'arguments')
assert.equal(run(['analyze',v,'--track','--fast'],2).code,'arguments')
assert.equal(run(['analyze',v,'--auto'],2).code,'arguments')
assert.equal(run(['verify',v,'--auto','--fast','--prompt','fixtures/red.txt'],2).code,'arguments')
fs.writeFileSync(root+'/blank.txt',' \n ')
assert.equal(run(['verify',v,'--prompt',root+'/blank.txt'],3).code,'empty_prompt')
assert.equal(run(['analyze',v],4).code,'model_missing')
assert.equal(run(['describe',v],2).code,'arguments')
assert.equal(run(['describe',v,'--time','0','--range','1:3'],2).code,'arguments')
assert.equal(run(['describe',v,'--time','0'],4).code,'model_missing')
const long='fixtures/reference.mp4'
const processUnderTest=spawn(cli,['frames',long,'--range','0:239','--json'])
let stdout=''
processUnderTest.stdout.on('data',b=>{stdout+=b})
const interrupt=setTimeout(()=>processUnderTest.kill('SIGINT'),250)
const [exit]=await once(processUnderTest,'close');clearTimeout(interrupt)
assert.equal(exit,130)
assert.equal(JSON.parse(stdout).error.code,'interrupted')
const after=run(['frames',long,'--range','0:5'])
assert.equal(after.frames.length,6)
assert.equal(run(['daemon','status']).running,false)
console.log('concurrency, corruption, interruption, model-free operation OK')
