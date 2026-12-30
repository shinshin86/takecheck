import {execFileSync} from 'node:child_process'
import fs from 'node:fs'
fs.mkdirSync('fixtures',{recursive:true})
process.chdir('fixtures')
function ff(name,args,input){
 if(fs.existsSync(name)&&fs.statSync(name).size>100)return
 execFileSync('ffmpeg',['-hide_banner','-loglevel','error','-y',...args,name],{input})
}
const width=320,height=180
const font=['111101101101111','010110010010111','111001111100111','111001111001111','101101111001001','111100111001111','111100111101111','111001001001001','111101111101111','111101111001111']
function sample(count,reverse=false){
 const bytes=Buffer.alloc(width*height*3*count)
 for(let n=0;n<count;n++){
  const rect=(x,y,w,h,color)=>{
   for(let j=y;j<y+h;j++)for(let i=x;i<x+w;i++){
    let k=((n*height+j)*width+i)*3
    bytes[k]=color[0];bytes[k+1]=color[1];bytes[k+2]=color[2]
   }
  }
  const white=[255,255,255],black=[0,0,0]
  rect(0,0,width,height,(n<count/2)!==reverse?[210,20,20]:[20,40,210])
  for(let i=0;i<8;i++)rect(8+i*18,8,16,16,n&(1<<i)?white:black)
  ;[...String(n).padStart(3,'0')].forEach((d,i)=>[...font[d]].forEach((v,p)=>{
   if(v==='1')rect(107+i*38+(p%3)*9,59+Math.floor(p/3)*9,9,9,white)
  }))
  rect(8+Math.floor(n*272/count),138,32,32,[255,210,30])
 }
 return bytes
}
const raw=['-f','rawvideo','-pix_fmt','rgb24','-s','320x180','-r','25','-i','-']
const avc=['-c:v','libx264','-crf','14','-pix_fmt','yuv420p','-g','40','-bf','3','-x264-params','scenecut=0','-video_track_timescale','1000']
ff('turn.mp4',[...raw,...avc],sample(150))
const flash=Buffer.alloc(width*height*3*17)
flash.fill(255,width*height*3*6,width*height*3*8)
ff('flash.mp4',[...raw,...avc],flash)
const pair=Buffer.alloc(width*height*3*16)
for(let n=0;n<16;n++)for(let y=0;y<32;y++)for(let x=0;x<32;x++){
 pair[((n*height+20+y)*width+16+8*n+x)*3]=255
 pair[((n*height+116+y)*width+272-8*n+x)*3+2]=255
}
ff('pair.mp4',[...raw,...avc],pair)
ff('vfr.mp4',[...raw,'-vf','setpts=N+floor(N/3)','-fps_mode','vfr',...avc],sample(48))
ff('long.mp4',[...raw,...avc,'-g','250'],sample(72))
ff('portrait.mov',['-display_rotation','90','-i','turn.mp4','-c','copy'])
ff('sar.mp4',['-i','turn.mp4','-vf','setsar=3/2',...avc])
ff('hevc.mov',[...raw,'-c:v','libx265','-tag:v','hvc1','-pix_fmt','yuv420p','-x265-params','log-level=error:keyint=16'],sample(36))
for(const name of ['red-blue','blue-red'])ff(name+'.mp4',['-f','lavfi','-i','color='+name.split('-')[0]+':s=320x180:r=24:d=1','-f','lavfi','-i','color='+name.split('-')[1]+':s=320x180:r=24:d=1','-filter_complex','[0:v][1:v]concat=n=2:v=1:a=0',...avc])
ff('reference.mp4',['-f','lavfi','-i','testsrc2=s=1920x1080:r=24:d=10','-c:v','libx264','-preset','veryfast','-g','48','-crf','19','-pix_fmt','yuv420p'])
ff('audio.mp4',['-f','lavfi','-i','sine=d=1','-c:a','aac'])
ff('hdr.mov',['-i','turn.mp4','-c','copy','-bsf:v','h264_metadata=transfer_characteristics=16:colour_primaries=9:matrix_coefficients=9','-movflags','+write_colr'])
for(const [name,prompt] of Object.entries({turn:'背景は赤から青に変わる。黄色の四角が右に動く。',red:'赤の後に青が映る。',blue:'青の後に赤が映る。',checks:'赤の後に青が映る。男性の声が聞こえる。悲しげな雰囲気。'}))
 if(!fs.existsSync(name+'.txt'))fs.writeFileSync(name+'.txt',prompt)
fs.mkdirSync('batch',{recursive:true})
for(let i=0;i<20;i++){
 const forward=i%2===0
 const c1=forward?'red':'blue',c2=forward?'blue':'red'
 const f=12+i
 ff('batch/take-'+String(i).padStart(2,'0')+'.mp4',['-f','lavfi','-i','color='+c1+':s=320x180:r=24:d='+(f/24),'-f','lavfi','-i','color='+c2+':s=320x180:r=24:d='+((48-f)/24),'-filter_complex','[0:v][1:v]concat=n=2:v=1:a=0',...avc])
}
