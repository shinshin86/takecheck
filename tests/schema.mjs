// Optional development dependency: Ajv 8. Install under a build directory.
import fs from 'node:fs'
import {createRequire} from 'node:module'
import path from 'node:path'
import {spawnSync} from 'node:child_process'
import assert from 'node:assert/strict'
const require=createRequire(path.resolve(process.argv[3]??'build/schema','package.json'))
const Ajv=require('ajv')
const ajv=new Ajv({strict:false})
const read=file=>JSON.parse(fs.readFileSync(file))
ajv.addSchema(read('schemas/response.schema.json'))
const cli=process.argv[2]??'build/takecheck'
const movie='fixtures/turn.mp4'
const args={describe:[movie,'--time','1.0'],doctor:[],info:[movie],frame:[movie,123],frames:[movie,'--range','74:75'],overview:[movie],diff:[movie,74,75],scan:[movie],keyframes:[movie],cache:['stats'],daemon:['status'],analyze:['fixtures/red-blue.mp4'],verify:['fixtures/red-blue.mp4','--prompt','fixtures/checks.txt']}
const examples=process.env.TAKECHECK_EXAMPLES
const localFields=new Set(['identity','pid','resources','after','timings','elapsed_ms','peak_footprint_bytes','calls'])
function example(result){
 const copy=structuredClone(result)
 const d=copy.data
 if(copy.ok){
  switch(copy.command){
   case 'doctor':
    copy.data={os:'macOS',arch:d.arch,memory_bytes:0,free_bytes:0,metal:'Metal',model:d.model,
     build_id:d.build_id,frame_extraction_available:d.frame_extraction_available}
    break
   case 'cache':
    copy.data={analysis_bytes:0,cache_bytes:0,explicit_bytes:0,limit_bytes:5000000000,
     removed_bytes:0,support_bytes:0,total_bytes:0}
    break
   case 'daemon':
    copy.data={running:false}
    break
   case 'bench':
    d.system={arch:d.system.arch,build_id:d.system.build_id}
    d.source.source='/work/reference.mp4'
    for(const measured of Object.values(d.cases))delete measured.samples
    break
  }
 }
 return JSON.parse(JSON.stringify(copy,(k,v)=>{
  if(localFields.has(k))return undefined
  if(typeof v==='string'&&path.isAbsolute(v))return '/work/'+path.basename(v)
  if(typeof v==='number'&&!Number.isInteger(v))return Number(v.toFixed(6))
  return v
 }))
}
function call(key,params,code){
 const r=spawnSync(cli,[key,...params.map(String),'--json'],{encoding:'utf8',maxBuffer:4e6})
 assert.equal(r.status,code,r.stdout.slice(0,500)+r.stderr)
 return JSON.parse(r.stdout)
}
if(examples)fs.mkdirSync(examples,{recursive:true})
for(const file of fs.readdirSync('schemas').filter(n=>n.endsWith('.schema.json')&&!n.startsWith('response'))){
 const key=file.split('.')[0]
 const validate=ajv.compile(read('schemas/'+file))
 const data=args[key]?call(key,args[key],0):read(process.argv[key==='model'?4:5])
 if(['scan','analyze','verify'].includes(key)){
  const extra=call(key,[...args[key],key==='verify'?'--fast':'--track'],0)
  assert(validate(extra),key+JSON.stringify(validate.errors))
  if(key==='verify'){
   const automatic=call(key,[...args[key],'--auto'],0)
   assert(validate(automatic),key+JSON.stringify(validate.errors))
  }
 }
 for(const result of [data,call(key,['--invalid-flag'],2)]){
 assert(validate(result),key+JSON.stringify(validate.errors))
 const copy=example(result)
 assert(validate(copy),key+JSON.stringify(validate.errors))
 const name=key+(copy.ok?'.ok':'.error')+'.json'
 if(examples)fs.writeFileSync(path.join(examples,name),JSON.stringify(copy,null,2)+'\n')
 else {
  const saved=read(path.join('schemas/examples',name))
  assert(validate(saved),name+JSON.stringify(validate.errors))
  assert.deepEqual(saved,example(saved),name+' contains local details')
 }
 }
 console.log(key,'OK')
}
