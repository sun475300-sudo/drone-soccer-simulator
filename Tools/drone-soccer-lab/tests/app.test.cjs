'use strict';
const test=require('node:test'),assert=require('node:assert/strict');
const {readFileSync}=require('node:fs'),vm=require('node:vm');
const app=readFileSync(require.resolve('../web/app.js'),'utf8');

async function review(accept=false,mediaEvents=false){
 const select=(...values)=>({value:values[0],options:values.map(value=>({value}))});
 const video=Object.assign(new EventTarget(),{paused:true,pause(){this.paused=true},readyState:4,duration:.2,currentTime:0,videoWidth:32,videoHeight:32,playbackRate:1});
 const controls={
  video,overlay:{getContext(){},setPointerCapture(){},getBoundingClientRect:()=>({left:0,top:0,width:32,height:32})},
  tracks:{replaceChildren(){this.children=[]},append(tr){this.children.push(tr)}},
  rules:select('FIDA','FAI'),speed:select('1','0.5','2'),sampleRate:select('10','15','30'),
  radius:{value:36,min:8,max:100},fps:{value:30,min:1,max:240},threshold:{value:.72,min:.4,max:.98},
  team:select('A','B'),role:select('striker','defender'),trackName:{value:''},
  eventType:select('공격 시도','득점'),eventTeam:select('A','B'),eventNote:{value:''}
 };
 const events={},downloads=[],prompts=[];
 const context={
  accept,mediaEvents,clearTimeout,confirm:msg=>{prompts.push(msg);return context.accept},
  ReviewCore:require('../web/core.js'),crypto,Blob,setTimeout,requestAnimationFrame(){},ResizeObserver:class{observe(){}},
  document:{getElementById:id=>controls[id]??={style:{}},createElement:()=>({
   style:{},append(){},setAttribute(){},getContext(){return{drawImage(){}}},toBlob:done=>setTimeout(()=>done(new Blob()),0)
  }),addEventListener(){}},
  imageDownload:name=>downloads.push(name),
  window:{addEventListener:(name,fn)=>events[name]=fn},
  URL:{createObjectURL:f=>f.name,revokeObjectURL(){}},download:(_,json)=>downloads.push(JSON.parse(json))
 };
 // Keep the real clip, save and tracking handlers. Only rendering and media I/O are simulated.
 const api=vm.runInNewContext(app+`
  draw=playlist=renderEvents=resize=()=>{};
  saveText=download;saveBlob=imageDownload;
  frame=()=>({width:32,height:32,data:new Uint8ClampedArray(32*32*4)});
  if(!mediaEvents)seekTo=async t=>{video.currentTime=t;await video.onseek?.()};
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

function recordedTrack(id,x){
 const point={t:0,x,y:.5,w:.25,h:.25,segment:'1',confidence:1,source:'manual'};
 return {id,name:id,team:'A',role:'striker',points:[point,{...point,t:.15,segment:'2'}]};
}

for(const interruption of ['seek','play']){
 test('an interrupted drag cannot annotate another frame: '+interruption,async()=>{
  const {controls,project,unsaved}=await review();
  const {video,overlay}=controls;
  controls.addTrack.onclick();
  overlay.onpointerdown({clientX:4,clientY:4});
  if(interruption==='play'){video.paused=false;video.onplay();video.pause()}
  else video.currentTime=.04;
  overlay.onpointerup({clientX:20,clientY:20});
  assert.equal(project().tracks.length,0);
  assert.equal(unsaved(),false);
  controls.addTrack.onclick();
  overlay.onpointerdown({clientX:4,clientY:4});
  overlay.onpointerup({clientX:20,clientY:20});
  assert.equal(project().tracks[0].points[0].t,video.currentTime);
 });
}

async function restoredPair(){
 const session=await review(true);
 const {project,controls,downloads,restore,set}=session;
 controls.video.currentTime=.15;
 project().tracks.push(recordedTrack('T1',.25),{...recordedTrack('T2',.75),team:'B'});
 for(const team of ['B','A','B']){
  set('eventTeam',team);set('eventNote','메모 '+project().events.length);controls.addEvent.onclick();
 }
 await controls.saveProject.onclick();
 await restore(downloads[0],true);
 return session;
}

test('simultaneous corrections and events retain their identities and order after restore',async()=>{
 const {controls,downloads}=await restoredPair();
 await controls.saveProject.onclick();
 assert.deepEqual(downloads[1].tracks,downloads[0].tracks);
 assert.deepEqual(downloads[1].events,downloads[0].events);
 assert.deepEqual(downloads[1].events.map(e=>[e.t,e.team]),[[.15,'B'],[.15,'A'],[.15,'B']]);
});

for(const change of ['delete','select','select during drag']){
 test('a pending correction cannot move to another aircraft after '+change,async()=>{
  const {controls,downloads,unsaved}=await restoredPair();
  const {overlay}=controls;
  controls.correctTrack.onclick();
  const start=()=>overlay.onpointerdown({pointerId:1,clientX:4,clientY:4});
  if(change==='select during drag')start();
  if(change==='delete')controls.removeTrack.onclick();
  else controls.tracks.children[1].onclick();
  await controls.saveProject.onclick();
  if(change!=='select during drag')start();
  overlay.onpointerup({pointerId:1,clientX:20,clientY:20});
  assert.equal(unsaved(),false);
  await controls.saveProject.onclick();
  assert.deepEqual(downloads.at(-1).tracks.at(-1),downloads[0].tracks[1]);
  assert.equal(controls.modeBadge.textContent,'수동 복기');
 });
}

test('only the drag owner can move, cancel or finish a correction',async()=>{
 const {controls,project,downloads,state,unsaved}=await restoredPair();
 const {overlay}=controls;
 controls.correctTrack.onclick();
 overlay.onpointerdown({pointerId:1,clientX:4,clientY:4});
 const foreign={pointerId:2,clientX:28,clientY:28};
 overlay.onpointerdown(foreign);overlay.onpointermove(foreign);
 assert.equal(state.drag.a.x,.125);
 assert.equal(state.drag.b.x,.125);
 overlay.onpointercancel(foreign);overlay.onpointerup(foreign);
 assert.equal(unsaved(),false);
 overlay.onpointerup({pointerId:1,clientX:20,clientY:20});
 assert.equal(project().tracks[0].points.length,2);
 assert.equal(project().tracks[0].points[1].x,.375);
 assert.equal(unsaved(),true);
 await controls.saveProject.onclick();
 assert.deepEqual(downloads.at(-1).tracks[1],downloads[0].tracks[1]);
 assert.deepEqual(downloads.at(-1).events,downloads[0].events);
});

test('a second pointer cannot release an unfinished rectangle',async()=>{
 const {controls,project,unsaved}=await review();
 const {overlay}=controls;
 controls.addTrack.onclick();
 overlay.onpointerdown({pointerId:1,clientX:4,clientY:4});
 overlay.onpointerup({pointerId:2,clientX:20,clientY:20});
 assert.equal(project().tracks.length,0);
 assert.equal(unsaved(),false);
 overlay.onpointercancel({pointerId:1});
 overlay.onpointerup({pointerId:1,clientX:20,clientY:20});
 assert.equal(project().tracks.length,0);
});

test('a seek abandoned by a clip switch cannot report an error on the next clip',async()=>{
 const {controls,state,activate}=await review(false,true);
 const pending=controls.nextFrame.onclick();
 activate(state.clips[1]);
 controls.addEvent.onclick();
 const message=controls.status.textContent;
 controls.video.dispatchEvent(new Event('error'));
 await pending;
 assert.equal(controls.status.textContent,message);
});

test('stopping tracking releases pending seek controls before a decoder answers',async()=>{
 const {controls,project,state,unsaved}=await review(true,true);
 project().tracks.push(recordedTrack('T1',.5));
 const pending=controls.analyze.onclick();
 assert.equal(state.running,true);
 controls.stop.onclick();
 await new Promise(resolve=>setTimeout(resolve,0));
 const released=!state.running&&!controls.analyze.disabled;
 controls.video.dispatchEvent(new Event('seeked'));
 await pending;
 assert.equal(released,true);
 assert.equal(unsaved(),false);
});

for(const cause of ['short interval','stop','decode error']){
 test('retracking preserves saved corrections without a new sample: '+cause,async()=>{
  const {project,state,controls,downloads,unsaved,prompts}=await review(true);
  project().tracks.push(recordedTrack('T1',.5));
  await controls.saveProject.onclick();
  if(cause==='short interval')state.outTime=.04;
  else controls.video.onseek=()=>{
   if(cause==='stop')controls.stop.onclick();
   else throw Error('decode error');
  };
  await controls.analyze.onclick();
  assert.deepEqual(project().tracks[0].points,downloads[0].tracks[0].points);
  assert.equal(unsaved(),false);
  assert.equal(prompts.length,cause==='short interval'?0:1);
 });
}

test('only tracks with an accepted replacement lose their old future points',async()=>{
 const {project,controls,unsaved}=await review(true);
 const tracks=[recordedTrack('T1',.25),recordedTrack('T2',.25),recordedTrack('T3',.75)];
 project().tracks.push(...tracks);
 await controls.analyze.onclick();
 for(const track of tracks.slice(0,2)){
  assert.equal(track._lost,true);
  assert.deepEqual(track.points,recordedTrack(track.id,.25).points);
 }
 assert.deepEqual(Array.from(tracks[2].points,pt=>pt.source),['manual','template','template']);
 assert.equal(unsaved(),true);
});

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

test('switching videos keeps unfinished track and event fields with their own clip',async()=>{
 const {controls,state,activate,set,downloads,unsaved}=await review();
 const draft={team:'B',role:'defender',trackName:'WG-02',eventType:'득점',eventTeam:'B',eventNote:'복귀 후 득점'};
 for(const [id,value] of Object.entries(draft))set(id,value);
 activate(state.clips[1]);
 assert.equal(controls.trackName.value,'');
 assert.equal(controls.eventNote.value,'');
 controls.addEvent.onclick();
 await controls.saveProject.onclick();
 const [event]=downloads[0].events;
 assert.deepEqual([event.type,event.team,event.note],['공격 시도','A','']);
 activate(state.clips[0]);
 for(const [id,value] of Object.entries(draft))assert.equal(controls[id].value,value);
 controls.addEvent.onclick();
 assert.equal(unsaved(),true);
 await controls.saveProject.onclick();
 assert.equal(downloads[1].events[0].note,draft.eventNote);
 assert.equal(downloads[1].events[0].team,'B');
});

test('snapshot filenames use the clip and time captured before image encoding',async()=>{
 const {controls,state,activate,downloads}=await review();
 controls.video.currentTime=.125;
 controls.snapshot.onclick();
 activate(state.clips[1]);controls.video.currentTime=0;
 await new Promise(resolve=>setTimeout(resolve,0));
 assert.deepEqual(downloads,['a_0.125.png']);
});

test('finishing a duplicate file lookup cannot undo a later selection round trip',async()=>{
 const {open,state,activate}=await review();
 const pending=open(new File(['b.mp4'],'b.mp4',{lastModified:1}));
 activate(state.clips[1]);activate(state.clips[0]);
 await pending;
 assert.equal(state.current.file.name,'a.mp4');
 assert.equal(state.clips.length,2);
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
