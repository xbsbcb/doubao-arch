const ed=document.getElementById('edit')
const mode = new URLSearchParams(location.search).get('mode')
if(mode.startsWith('popup')){
  Object.assign(ed.style,{position:'fixed',left:'28px',right:'28px',minHeight:'0',height:'38px',
     padding:'6px',top:mode==='popup-top'||mode==='popup-reflow'?'40px':'auto',
     bottom:mode==='popup-top'||mode==='popup-reflow'?'auto':mode==='popup-mid'?'150px':mode==='popup-dock'?'214px':'14px'})
  ed.firstElementChild.style.margin='0'
  if(mode==='popup-reflow'){
    ed.addEventListener('input',()=>{
      if(ed.innerText.includes('北京')){
        Object.assign(ed.style,{top:'auto',bottom:'14px'})
        requestAnimationFrame(()=>record({type:'relayout'}))
      }
    },{once:true})
  }
}
function record(e) {
  const sel=getSelection()
  if((e.type==='ready'||e.type==='relayout')&&mode.startsWith('popup')){
    const r=sel.getRangeAt(0).getBoundingClientRect()
    console.log('QA:'+JSON.stringify({type:'geometry',caret:[r.x,r.y,r.width,r.height],
                  inner:[innerWidth,innerHeight],origin:[screenX,screenY],box:ed.getBoundingClientRect().toJSON()}))
  }
  if (mode==='firefox')document.title='QA / '+ed.innerText
  console.log('QA:'+JSON.stringify({t:Date.now(),type:e.type,kind:e.inputType,
    key:e.key,code:e.code,alt:e.altKey,repeat:e.repeat,data:e.data,text:ed.innerText,cursor:sel.focusOffset,
    active:document.activeElement===ed,isComposing:e.isComposing}))
}
for(const type of ['keydown','keyup','focus','blur','compositionstart','compositionend','compositionupdate','beforeinput','input','selectionchange'])
  document.addEventListener(type,record,true)
setTimeout(()=>{
 const el=ed.querySelector('p')
 if(mode!=='typing'&&mode!=='empty')el.textContent='会议记录「」结束'
 else el.innerHTML='<br>'
 ed.focus()
 getSelection().collapse(el.firstChild.nodeType===3?el.firstChild:el,mode==='typing'||mode==='empty'?0:5)
 setTimeout(()=>record({type:'ready'}),300)
},250)
