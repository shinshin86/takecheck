import fs from 'node:fs'
import {execFileSync} from 'node:child_process'
import assert from 'node:assert/strict'
const cli=process.argv[2]??'build/takecheck'
const run=(...args)=>JSON.parse(execFileSync(cli,[...args.map(String),'--json'])).data
const root=fs.mkdtempSync('fixtures/sequence-')
const prompt=root+'/sequence.txt'
fs.writeFileSync(prompt,'黄色の後にマゼンタが映る。')
for(let reversed=0;reversed<=1;reversed++){
 const file=root+'/'+reversed+'.mov'
 const colors=reversed?['magenta','yellow']:['yellow','magenta']
 const cut=reversed?35:17
 execFileSync('ffmpeg',['-hide_banner','-loglevel','error','-f','lavfi','-i','color='+colors[0]+':s=180x320:r=30:d='+(cut/30),'-f','lavfi','-i','color='+colors[1]+':s=180x320:r=30:d='+((60-cut)/30),'-filter_complex','[0:v][1:v]concat=n=2:v=1:a=0','-c:v','libx265','-tag:v','hvc1','-x265-params','log-level=error:keyint=15',file])
 const r=run('verify',file,'--prompt',prompt,'--refresh')
 const c=r.checks[0]
 console.log(JSON.stringify({colors,cut,summary:r.summary,verdict:r.verdict,frame:c.transition_frame,frames:c.evidence.map(x=>x.frame)}))
 assert.equal(r.verdict,reversed?'mismatch':'match')
 assert.equal(c.transition_frame,cut)
 for(const f of c.evidence)assert.equal(run('frame',file,f.frame).pts,f.pts)
}
