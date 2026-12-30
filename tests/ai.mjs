import {execFileSync,spawnSync} from 'node:child_process'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import path from 'node:path'
const cli=process.argv[2]??'build/takecheck'
const run=(...args)=>JSON.parse(execFileSync(cli,[...args.map(String),'--json'])).data
const v='fixtures/red-blue.mp4'
const verify=name=>run('verify',v,'--prompt','fixtures/'+name+'.txt')
const a=verify('checks'),b=verify('blue'),c=verify('red')
assert.equal(a.verdict,'review')
assert(a.checks.some(x=>x.verdict==='unknown'&&x.quote.includes('声')))
assert(a.checks.some(x=>x.verdict==='review'))
assert.equal(b.verdict,'mismatch');assert.equal(c.verdict,'match')
assert(b.analysis_hit&&c.analysis_hit)
assert.deepEqual(a.timeline,b.timeline)
assert.deepEqual(b.timeline,c.timeline)
assert.match(a.summary,/赤.*青/)
assert.match(run('analyze','fixtures/blue-red.mp4').summary,/青.*赤/)
const inspect=run('analyze',v,'--refresh')
const promptStats=inspect.calls[0].inference
assert(promptStats.rgb_bytes>0)
assert.equal(promptStats.vision_cache_hits,0)
assert(promptStats.image_chunks>0 && promptStats.image_tokens>0 && promptStats.prefill_batches>0)
const phases=['setup_ms','image_load_ms','prepare_ms','vision_ms','prefill_ms']
assert(phases.every(k=>promptStats[k]>=0))
assert(Math.abs(phases.reduce((s,k)=>s+promptStats[k],0)-promptStats.vision_and_prefill_ms)<.001)
assert(promptStats.sampling_ms>=0 && promptStats.sampling_ms<=promptStats.generation_ms)
assert(promptStats.temporal_pairs.every(([i,j])=>j>i && (i>=24 || j<24)))
assert.equal(inspect.timeline[0].scene_metrics.abrupt_changes,1)
assert(inspect.timeline[0].scene_metrics.brightness_range>0)
assert.deepEqual(inspect.timeline,a.timeline)
for(const r of [a,b,c]){
 for(const check of r.checks){
 if(['match','mismatch'].includes(check.verdict))assert(check.evidence.length>=2)
 for(const e of check.evidence){
 assert(r.observed_frames.includes(e.frame))
 const f=run('frame',v,e.frame)
 assert.equal(e.pts,f.pts)
 assert(fs.readFileSync(e.path).equals(fs.readFileSync(f.path)))
 }
 }
}
const dir=fs.mkdtempSync(path.join(path.dirname(cli),'ai-test-'))
fs.copyFileSync(v,dir+'/a.mp4')
fs.writeFileSync(dir+'/b.mov','corrupt')
fs.copyFileSync(v,dir+'/c.mp4')
fs.symlinkSync(path.resolve(v),dir+'/d.mp4')
const batch=spawnSync(cli,['verify',dir,'--prompt','fixtures/red.txt','--json'],{encoding:'utf8'})
assert.equal(batch.status,7)
assert.deepEqual(JSON.parse(batch.stdout).data.results.map(r=>r.ok),[true,false,true])
console.log('AI order, four verdicts, evidence, prompt isolation, partial failure OK')
const turn=run('verify','fixtures/turn.mp4','--prompt','fixtures/turn.txt')
const transition=turn.checks.find(c=>c.quote.includes('背景'))
assert.equal(transition.verdict,'match')
assert.deepEqual(transition.evidence.map(f=>f.frame),[74,75])
assert.notEqual(turn.checks.find(c=>c.quote.includes('四角')).verdict,'mismatch')
// The action description must not see either directional claim, even
// when the decoder shares the entire image prefix between two sequences.
const clip='fixtures/turn.mp4'
const reverse=dir+'/reverse.txt'
fs.writeFileSync(reverse,fs.readFileSync('fixtures/turn.txt','utf8').replace('右','左'))
const paired=prompt=>run('verify',clip,'--auto','--prompt',prompt,'--refresh')
const right=paired('fixtures/turn.txt'),left=paired(reverse)
assert.equal(right.summary,left.summary)
for(const d of [right,left]){
 const {inference:i,resources}=d.calls[0]
 assert(!d.cache_hit && !d.automation.fast_hit)
 assert.equal(d.checks.length,2)
 assert.deepEqual(d.checks.find(c=>c.quote.includes('背景')).evidence.map(f=>f.frame),[74,75])
 if(resources.pressure===1 && d.tracking.keyframes.length>4){
  assert.equal(i.sequences,2)
  assert.equal(i.images,d.tracking.keyframes.length)
  assert(i.generation_steps<i.generated_tokens)
  assert.equal(i.prefix_tokens_reused,0)
  assert(i.vision_cache_hits<i.image_chunks)
 }
}
assert.equal(run('analyze',clip,'--track').summary,left.summary)
assert.equal(run('analyze',clip,'--track','--refresh').summary,left.summary)
const cachedFast=run('verify',clip,'--fast','--prompt',reverse)
assert(cachedFast.cache_hit && cachedFast.calls.length===0)
for(const c of cachedFast.checks){
 const final=left.checks.find(x=>x.id===c.id)
 assert.equal(c.verdict,final.initial?.verdict??final.verdict)
}
const mixed=run('verify','fixtures/reference.mp4','--prompt','fixtures/red.txt')
assert.equal(mixed.verdict,'review')
console.log('mixed colours, exact transition and direction guard OK')
const exported=run('verify',v,'--prompt','fixtures/red.txt','--out',dir)
assert(exported.cache_hit)
const copyDir=path.dirname(exported.artifacts.verification)
assert.notEqual(copyDir,path.dirname(c.artifacts.verification))
for(const name of ['overview','motion','timeline']){
 const copy=exported.artifacts[name],original=c.artifacts[name]
 assert.equal(path.dirname(copy),copyDir)
 assert(fs.readFileSync(original).equals(fs.readFileSync(copy)))
}
const copy=exported.checks[0].evidence[0].path
const original=c.checks[0].evidence[0].path
assert.equal(path.dirname(copy),copyDir)
assert(fs.readFileSync(original).equals(fs.readFileSync(copy)))
const bytes=fs.readFileSync(original)
fs.writeFileSync(copy,'modified export')
assert(bytes.equals(fs.readFileSync(original)))
console.log('independent report exports OK')
const preview=run('analyze',v,'--fast','--refresh')
assert.equal(preview.sampling,'preview')
assert.equal(preview.calls[0].inference.images,12)
assert.equal(preview.observed_frames.at(-1),47)
assert.notEqual(preview.artifacts.timeline,a.artifacts.timeline)
assert.notEqual(preview.artifacts.analysis,a.artifacts.analysis)
assert(run('analyze',v,'--fast').cache_hit)
assert.deepEqual(run('analyze',v).timeline,a.timeline)
const action=run('analyze',v,'--track','--refresh')
assert(!action.cache_hit && action.summary.length>0)
assert.deepEqual(action.observed_frames,action.tracking.keyframes)
assert.deepEqual(action.timeline[0].frames,action.observed_frames)
assert.equal(action.calls[0].inference.images,action.observed_frames.length)
assert(run('analyze',v,'--track').cache_hit)
const quick=(name,...flags)=>run('verify',v,'--fast','--prompt','fixtures/'+name+'.txt',...flags)
const q=quick('red')
assert(q.analysis_hit && q.calls.length===0)
assert.equal(q.verdict,'match')
assert.equal(q.checks[0].evidence_source,'measured_colour')
assert.deepEqual(q.checks[0].evidence.map(f=>f.frame),[23,24])
assert.deepEqual(q.tracking.keyframes,action.observed_frames)
assert.notEqual(q.artifacts.timeline,action.artifacts.timeline)
assert.notEqual(q.artifacts.verification,c.artifacts.verification)
assert.equal(quick('blue').verdict,'mismatch')
assert(quick('red').cache_hit)
const freshCheck=quick('red','--refresh','--out',dir)
assert(!freshCheck.analysis_hit && !freshCheck.cache_hit)
assert.equal(freshCheck.verdict,'match')
assert.equal(path.dirname(freshCheck.tracking.tracking_path),path.dirname(freshCheck.artifacts.verification))
assert.deepEqual(JSON.parse(fs.readFileSync(freshCheck.tracking.tracking_path)).tracking.keyframes,
                 freshCheck.tracking.keyframes)
assert.equal(verify('red').summary,c.summary)
assert.equal(run('analyze',v,'--track').summary,action.summary)
const auto=(name,...flags)=>run('verify',v,'--auto','--prompt','fixtures/'+name+'.txt',...flags)
const automated=auto('red')
assert(automated.automation.fast_hit && automated.analysis_hit)
assert.deepEqual(automated.automation.pending,[])
assert.deepEqual(automated.checks,q.checks)
assert.equal(automated.calls.length,0)
assert.equal(automated.summary,action.summary)
assert.notEqual(automated.artifacts.verification,q.artifacts.verification)
assert(auto('red').cache_hit)
assert.equal(auto('blue').verdict,'mismatch')
const protectedChecks=quick('checks')
const mixedAuto=auto('checks')
assert(mixedAuto.automation.fast_hit)
for(const check of protectedChecks.checks){
 const final=mixedAuto.checks.find(c=>c.id===check.id)
 if(check.verdict!=='review')assert.deepEqual(final,check)
}
assert.deepEqual(quick('checks').checks,protectedChecks.checks)
assert(mixedAuto.automation.retried.every(id=>mixedAuto.automation.pending.includes(id)))
assert(mixedAuto.automation.remaining.length>0 && mixedAuto.automation.retried.length===0)
assert.equal(auto('checks').calls.length,0)
const autoBatch=spawnSync(cli,['verify',dir,'--auto','--prompt','fixtures/red.txt','--json'],{encoding:'utf8'})
assert.equal(autoBatch.status,7)
const autoResults=JSON.parse(autoBatch.stdout).data.results
assert.deepEqual(autoResults.map(r=>r.ok),[true,false,true])
for(const r of autoResults.filter(r=>r.ok)){
 assert.deepEqual(r.automation.pending,[])
 assert.equal(r.verdict,'match')
 assert.equal(r.calls.length,0)
 assert.equal(JSON.parse(fs.readFileSync(r.path)).data.verdict,r.verdict)
}
const absent=dir+'/absent.txt'
fs.writeFileSync(absent,'人物が目を開く。人物が片手を上げる。最後のフレームは青い。')
const challenge=(...args)=>run('verify',v,'--prompt',absent,...args)
const initial=challenge('--fast')
const result=challenge('--auto','--out',dir)
assert(result.automation.fast_hit)
assert.deepEqual(result.automation.pending,initial.checks.filter(x=>x.verdict==='review').map(x=>x.id).sort())
assert.deepEqual(result.automation.resolved,[])
for(const id of result.automation.retried){
 const check=result.checks.find(x=>x.id===id)
 assert.equal(check.initial.verdict,'review')
 assert.equal(check.verdict,'review')
 assert(check.rechecked_frames.every(n=>result.observed_frames.includes(n)))
}
assert.deepEqual(challenge('--fast').checks,initial.checks)
assert(challenge('--auto').cache_hit)
// A cold pass may reuse its own exact images, never another pass's prefix.
for(let pass=0;pass<2;pass++){
 const fresh=challenge('--auto','--refresh')
 assert(!fresh.cache_hit && !fresh.automation.fast_hit)
 const [initialCall]=fresh.calls
 assert.equal(initialCall.inference.prefix_tokens_reused,0)
 // Solid colour frames can have identical pixels even within one call.
 assert(initialCall.inference.vision_cache_hits<initialCall.inference.image_chunks)
 assert.deepEqual(fresh.automation.resolved,[])
 // A time-anchored request can precede the two full sets of keyframes.
 const full=fresh.calls.filter(c=>c.inference.images===fresh.tracking.keyframes.length)
 if(fresh.tracking.keyframes.length>4 && fresh.calls.every(c=>c.resources.pressure===1 && c.pid===initialCall.pid)){
  assert.equal(full.length,2)
  const [first,next]=full.map(c=>c.inference)
  assert.equal(first.prefix_tokens_reused,0)
  assert.equal(next.vision_cache_hits,next.image_chunks)
  if(first.image_tokens>=512)assert.equal(next.prefix_tokens_reused,512)
 }
 const evidence=d=>d.checks.map(c=>[c.id,c.verdict,c.reason,c.evidence.map(f=>[f.frame,f.pts])])
 assert.deepEqual(evidence(fresh),evidence(result))
}
console.log('automatic verdict preservation and cache separation OK')
console.log('tracking, prompt isolation and measured transitions OK')
const point=run('describe',v,'--time','1.0','--refresh')
assert.deepEqual(point.observed_frames,[24])
assert.equal(point.calls[0].inference.images,1)
const same=run('describe',v,'--time','1.01','--out',dir)
assert(same.cache_hit && same.calls.length===0)
assert.equal(point.summary,same.summary)
assert.notEqual(point.frames[0].path,same.frames[0].path)
assert(fs.readFileSync(point.frames[0].path).equals(fs.readFileSync(same.frames[0].path)))
const sequence=run('describe',v,'--range','22:25')
assert.deepEqual(sequence.observed_frames,[22,23,24,25])
assert.equal(sequence.frames.length,4)
assert.equal(sequence.motion.measured_frames,4)
assert(sequence.motion.abrupt_changes.includes(24))
assert.equal(sequence.method,'vision')
assert.deepEqual(sequence.frames.map(f=>f.frame),sequence.observed_frames)
assert.equal(sequence.interval_s[0],run('frame',v,22).time_s)
assert.deepEqual(run('scan',v,'--range','22:25').keyframes,sequence.observed_frames)
const burst=run('describe','fixtures/flash.mp4','--range','0:16','--refresh')
assert.deepEqual(burst.observed_frames,[0,5,6,8,16])
assert.deepEqual(run('scan','fixtures/flash.mp4','--range','0:16').keyframes,burst.observed_frames)
assert.equal(burst.motion.brief_changes.length,1)
assert.equal(burst.motion.brief_changes[0].last,7)
assert(Math.abs(burst.motion.brief_changes[0].duration_s-.08)<1e-6)
const pair=run('describe','fixtures/pair.mp4','--range','0:15','--refresh')
assert.equal(pair.method,'color_track')
assert.equal(pair.calls.length,0)
assert.deepEqual(pair.observed_frames,[0,15])
assert.equal(pair.motion.color_track.regions.length,2)
assert.equal(pair.summary,'赤の領域が右へ移動。青の領域が左へ移動。')
const pairAnalysis=run('analyze','fixtures/pair.mp4','--refresh')
const together=pairAnalysis.timeline[0]
assert.equal(together.movement,pair.summary)
for(const region of together.foreground.regions){
 assert.equal(region.path[0].frame,0)
 assert.equal(region.path.at(-1).frame,15)
 assert(region.path.every(p=>together.observed_frames.includes(p.frame)))
}
// Adjacent queries can share the pixels of three original frames. The
// complete result cache must not hide this check, even on repeated test runs.
const overlapFile=path.join(dir,'adjacent.mp4')
fs.copyFileSync('fixtures/turn.mp4',overlapFile)
const overlap=(s,...args)=>run('describe',overlapFile,'--range',s,...args)
const first=overlap('60:63')
const next=overlap('61:64')
const fresh=overlap('61:64','--refresh')
assert.deepEqual(next.observed_frames,[61,62,63,64])
assert.equal(next.summary,fresh.summary)
assert.equal(fresh.calls[0].inference.vision_cache_hits,0)
if(!first.cache_hit&&!next.cache_hit){
 const calls=[first,next].map(x=>x.calls[0])
 if(calls.every(x=>x.resources.pressure===1&&x.inference.vision_cache_bytes>0)&&calls[0].pid===calls[1].pid)
  assert(calls[1].inference.vision_cache_hits>=3)
}
const prompts=dir+'/times.txt'
fs.writeFileSync(prompts,'0.98秒に赤い画面が映る。1.00秒に青い画面が映る。最後のフレームは赤い。9.5秒に緑色が映る。ずっと青い。')
const anchored=run('verify',v,'--prompt',prompts)
const byID=Object.fromEntries(anchored.checks.map(c=>[c.id,c]))
for(const [id,n] of [['c01',23],['c02',24],['c03',47]]){
 const c=byID[id]
 assert.deepEqual(c.rechecked_frames,[n])
 assert.deepEqual(c.evidence.map(e=>e.frame),[n])
 assert(anchored.observed_frames.includes(n))
}
assert.equal(byID.c04.verdict,'review')
assert.deepEqual(byID.c04.evidence,[])
assert.notEqual(byID.c05.verdict,'match')
assert.deepEqual(anchored.timeline,a.timeline)
console.log('targeted descriptions, exact timing and continuity checks OK')
