'use strict';
const test=require('node:test'),assert=require('node:assert/strict');
const {readFileSync}=require('node:fs'),vm=require('node:vm');
const app=readFileSync(require.resolve('../web/app.js'),'utf8');

async function review(){
 const select=(...values)=>({value:values[0],options:values.map(value=>({value}))});
 const video={pause(){},readyState:4,duration:.2,currentTime:0,videoWidth:32,videoHeight:32,playbackRate:1};
 const controls={
  video,overlay:{getContext(){}},rules:select('FIDA','FAI'),speed:select('1','0.5','2'),sampleRate:select('10','15','30'),
  radius:{value:36,min:8,max:100},fps:{value:30,min:1,max:240},threshold:{value:.72,min:.4,max:.98}
 };
 const events={},downloads=[],prompts=[];
 const context={
  confirm:msg=>{prompts.push(msg);return context.accept},
  ReviewCore:require('../web/core.js'),Blob,setTimeout,requestAnimationFrame(){},ResizeObserver:class{observe(){}},
  document:{getElementById:id=>controls[id]??={style:{}},createElement:()=>({getContext(){}}),addEventListener(){}},
  window:{addEventListener:(name,fn)=>events[name]=fn},
  URL:{createObjectURL:f=>f.name,revokeObjectURL(){}},download:(_,json)=>downloads.push(JSON.parse(json))
 };
 // Keep the real clip, save and tracking handlers. Only rendering and media I/O are simulated.
 const api=vm.runInNewContext(app+`
  draw=playlist=renderEvents=renderTracks=resize=()=>{};
  saveText=download;
  frame=()=>({width:32,height:32,data:new Uint8ClampedArray(32*32*4)});
  seekTo=async t=>{video.currentTime=t;await video.onseek?.()};
  ({state,activate,project,clipName})
 `,context);
 const files=['a.mp4','b.mp4'].map(name=>new File([name],name,{lastModified:1}));
 const open=(...files)=>controls.fileInput.onchange({target:{files}});
 const restore=(data,accept=false)=>{
  context.accept=accept;
  return controls.loadProject.onchange({target:{files:[new Blob([JSON.stringify(data)])]}});
 };
 await open(...files);
 video.onloadedmetadata();
 const activate=clip=>{api.activate(clip);video.onloadedmetadata()};
 const set=(id,value)=>{const input=controls[id];input.value=value;input.oninput?.();input.onchange?.()};
 const unsaved=()=>{let warned=false;events.beforeunload({preventDefault(){warned=true}});return warned};
 return {...api,activate,controls,downloads,set,unsaved,open,restore,prompts};
}

test('points recorded after a mid-run save restore the unsaved warning',async()=>{
 const {controls,project,downloads,unsaved}=await review();
 project().tracks.push({id:'T1',name:'test',team:'A',role:'striker',points:[{t:0,x:.5,y:.5,w:.25,h:.25,segment:'1',confidence:1,source:'manual'}]});
 controls.video.onseek=async()=>{if(controls.video.currentTime>.15)await controls.saveProject.onclick()};
 await controls.analyze.onclick();
 assert.equal(downloads[0].tracks[0].points.length,2);
 assert.equal(project().tracks[0].points.length,3);
 assert.equal(unsaved(),true);
 await controls.saveProject.onclick();
 assert.equal(downloads[1].tracks[0].points.length,3);
 assert.equal(unsaved(),false);
});

test('a project beyond the event limit cannot be saved as a clean download',async()=>{
 const {controls,project,set,downloads,unsaved}=await review();
 set('fps','25');
 project().events=Array(10001).fill({t:0,type:'메모',team:'A',note:''});
 await controls.saveProject.onclick();
 assert.equal(downloads.length,0);
 assert.match(controls.status.textContent,/저장 실패/);
 assert.equal(unsaved(),true);
});

test('switching clips restores the rule profile, playback and tracking settings',async()=>{
 const {controls,state,activate,set,downloads,unsaved}=await review();
 set('rules','FAI');set('speed','2');set('sampleRate','30');set('radius','42');set('threshold','.83');
 await controls.saveProject.onclick();
 activate(state.clips[1]);
 assert.equal(controls.rules.value,'FIDA');
 assert.equal(controls.video.playbackRate,1);
 assert.equal(controls.thresholdValue.textContent,'0.72');
 assert.equal(unsaved(),false);
 set('fps','25');set('speed','0.5');
 assert.equal(unsaved(),true);
 await controls.saveProject.onclick();
 activate(state.clips[0]);await controls.saveProject.onclick();
 assert.equal(controls.rules.value,'FAI');
 assert.equal(controls.video.playbackRate,2);
 assert.equal(controls.thresholdValue.textContent,'0.83');
 assert.equal(downloads[1].settings.fps,25);
 assert.equal(downloads[1].rules,'FIDA');
 assert.deepEqual(downloads[2].settings,{fps:30,speed:2,sampleRate:30,radius:42,threshold:.83});
 assert.deepEqual(downloads[0].settings,downloads[2].settings);
});

test('equal file metadata keeps distinct videos and deduplicates only equal contents',async()=>{
 const {open,state,clipName}=await review();
 const clip=text=>new File([text],'game.mp4',{lastModified:1});
 await open(clip('aaaa'),clip('bbbb'),clip('aaaa'));
 assert.equal(state.clips.length,4);
 assert.notEqual(clipName(state.clips[2]),clipName(state.clips[3]));
 await open(clip('bbbb'));
 assert.equal(state.current,state.clips[3]);
});

test('wrong content is rejected before any replacement, matching content restores',async()=>{
 const {controls,state,downloads,open,restore,set,prompts,unsaved,project}=await review();
 set('fps','24');await controls.saveProject.onclick();
 const saved=downloads[0];
 assert.match(saved.video.fingerprint,/^sha256-blocks-v1:[a-f0-9]{64}$/);
 await open(new File(['wrong'],'a.mp4',{lastModified:1}));controls.video.onloadedmetadata();
 set('fps','60');await restore(saved,true);
 assert.match(controls.status.textContent,/영상 내용이 다릅니다/);
 assert.equal(prompts.length,0);assert.equal(unsaved(),true);
 assert.equal(project().settings.fps,60);
 await open(new File(['a.mp4'],'a.mp4',{lastModified:3}));controls.video.onloadedmetadata();
 assert.equal(state.current,state.clips[0]);
 await restore(saved);
 assert.match(controls.status.textContent,/복원했습니다/);
 assert.equal(project().settings.fps,24);
});

test('legacy JSON requires confirmation and is upgraded on next save',async()=>{
 const {controls,downloads,restore,set,prompts,project}=await review();
 set('fps','24');await controls.saveProject.onclick();
 const saved=downloads[0];delete saved.video.fingerprint;
 set('fps','30');await restore(saved);
 assert.match(prompts[0],/이전 저장본/);
 assert.equal(project().settings.fps,30);
 await restore(saved,true);
 assert.equal(project().settings.fps,24);
 await controls.saveProject.onclick();
 assert.ok(downloads[1].video.fingerprint);
});

test('an outstanding project read cannot overwrite a later clip selection',async()=>{
 const {controls,downloads,activate,state,prompts}=await review();
 await controls.saveProject.onclick();
 const file={size:100,text:async()=>JSON.stringify(downloads[0])};
 const pending=controls.loadProject.onchange({target:{files:[file]}});
 activate(state.clips[1]);activate(state.clips[0]);
 const message=controls.status.textContent;
 await pending;
 assert.equal(controls.status.textContent,message);
 assert.equal(prompts.length,0);
});

test('saving during a clip switch downloads only the requested clip and keeps other edits dirty',async()=>{
 const {controls,downloads,activate,state,set,unsaved}=await review();
 set('fps','24');
 const pending=controls.saveProject.onclick();
 activate(state.clips[1]);set('fps','60');
 await pending;
 assert.equal(downloads[0].video.name,'a.mp4');
 assert.equal(downloads[0].settings.fps,24);
 assert.equal(state.clips[0].dirty,false);
 assert.equal(unsaved(),true);
});
