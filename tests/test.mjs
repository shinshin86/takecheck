import {execFileSync,spawnSync} from 'node:child_process'
import {strict as assert} from 'node:assert'
import fs from 'node:fs'
import path from 'node:path'
import {createHash} from 'node:crypto'
const cli=process.argv[2],tmp=fs.mkdtempSync(path.join(path.dirname(cli),'tc-tests-'))
function run(args,code=0){
 const result=spawnSync(cli,[...args.map(String),'--json'],{encoding:'utf8'})
 const {status,stdout,stderr}=result
 assert.equal(status,code,JSON.stringify({args,status,stdout:stdout.slice(0,600),stderr}))
 assert.equal(stdout.split('\n').length,2)
 const j=JSON.parse(stdout)
 assert.equal(j.ok,!code);assert.equal(j.schema_version,1);assert(Array.isArray(j.warnings))
 if(code){assert(j.error.code&&j.error.recovery&&j.error.message);return j.error.code}
 assert.equal(j.error,null);return j.data
}
const hash=p=>createHash('sha256').update(fs.readFileSync(p)).digest('hex')
const source='fixtures/turn.mp4',before=hash(source)
const raw=(input,args=[])=>execFileSync('ffmpeg',['-loglevel','error',...args,'-i',input,'-pix_fmt','gray','-fps_mode','passthrough','-f','rawvideo','-'],{maxBuffer:30e6})
const id=(buf,n,rot)=>{
 let v=0
 for(let k=0;k<8;k++){
 const x=16+k*18, i=rot?(319-x)*180+16:16*320+x
 if(buf[n*320*180+i]>128)v|=1<<k
 }
 return v
}
for(const [name,count] of Object.entries({'vfr.mp4':48,'long.mp4':72,'hevc.mov':36,'turn.mp4':150,'portrait.mov':150})){
 const file='fixtures/'+name,rot=name.includes('portrait')
 const info=run(['info',file])
 assert.deepEqual([info.width,info.height],rot?[180,320]:[320,180])
 const truth=raw(file)
 const times=JSON.parse(execFileSync('ffprobe',['-v','error','-select_streams','v:0','-show_entries','frame=pts_time','-of','json',file])).frames.map(f=>Number(f.pts_time))
 const seq=run(['frames',file,'--range','0:'+(count-1),'--refresh'])
 assert.equal(seq.frames.length,count);assert.equal(seq.frame_count,count)
 const actual=raw(path.join(path.dirname(seq.frames[0].path),'f%06d.png'),['-start_number','0','-framerate','25'])
 for(let n=0;n<count;n++){
 assert.equal(id(truth,n,rot),n)
 assert.equal(id(actual,n,rot),n,name+' pixels #'+n)
 const ref=seq.frames[n];assert.equal(ref.time_s,times[n])
 for(const delta of [-1,0,1]){
 const value=(times[n]+delta/1e6).toFixed(6)
 if(!n&&delta<0){run(['frame',file,'--time',value],2);continue}
 const f=run(['frame',file,'--time',value])
 assert.equal(f.frame,delta<0?n-1:n,name+' '+value)
 assert.equal(f.path,seq.frames[f.frame].path)
 }
 }
 for(const n of [0,1,Math.floor(count/2),count-1]){
 const f=run(['frame',file,n,'--out',tmp]);assert.equal(hash(f.path),hash(seq.frames[n].path))
 }
 run(['frame',file,count],2);run(['frame',file,'--time',seq.duration_s.toFixed(8)],2)
 console.log(name,count,seq.decoder,'OK')
}
assert.equal(run(['frames',source,'--range','80:120']).frames.length,41)
assert.equal(run(['info','fixtures/sar.mp4']).width,480)
const local=run(['scan',source,'--range','70:77','--out',tmp])
assert.equal(local.motion.measured_frames,8)
assert.deepEqual(local.keyframes.slice(0,1),[70])
assert.equal(local.keyframes.at(-1),77)
assert.deepEqual(JSON.parse(fs.readFileSync(local.path)),local.motion)
assert.deepEqual(run(['scan',source,'--range','17:17']).keyframes,[17])
run(['scan',source,'--range','12:1'],2)
run(['scan',source,'--fast'],2)
const sheet=run(['overview',source,'--refresh'])
assert.equal(sheet.cells.length,12)
for(const c of sheet.cells)assert.equal(id(raw(run(['frame',source,c.frame]).path),0,false),c.frame)
assert(run(['overview',source]).cache_hit)
fs.writeFileSync(sheet.path,'broken');assert(!run(['overview',source]).cache_hit)
const keys=run(['keyframes',source]);assert(keys.frames.every(f=>f.reason&&fs.existsSync(f.path)))
assert.equal(run(['diff',source,4,4]).luma_diff,0)
assert(run(['diff',source,4,80]).luma_diff>0)
assert.equal(run(['info','fixtures/audio.mp4'],3),'no_video')
assert.equal(run(['info','fixtures/hdr.mov'],3),'unsupported_hdr')
const file=tmp+'/日本語 動画.mp4'
fs.writeFileSync(file,'');assert.equal(run(['info',file],3),'empty')
fs.writeFileSync(file,'broken');assert.equal(run(['info',file],3),'corrupt')
fs.copyFileSync(source,file);const first=run(['frame',file,0])
fs.copyFileSync('fixtures/vfr.mp4',file);assert.equal(run(['frame',file,0]).frame_count,48)
assert.equal(first.frame_count,150)
run(['overview',file,'--out',file],6)
run(['frame',source,'--time','-1'],2);run(['frames',source,'--range','40:2'],2)
assert.equal(hash(source),before)
assert(run(['cache','stats']).cache_bytes>0)
process.env.TAKECHECK_CACHE_BYTES='1';assert.equal(run(['cache','prune']).cache_bytes,0)
console.log('Frame extraction and cache checks passed')
