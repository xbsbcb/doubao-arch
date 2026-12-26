// Completely local editable fixture for a private compositor, with synthetic text only.
const {app, BrowserWindow, session} = require('electron')
const fs = require('node:fs')
const path = require('node:path')
const dir = process.env.DBA_CHECK_DIR
if (!process.env.XDG_RUNTIME_DIR?.startsWith('/tmp/doubao-niri.') || !dir)
  throw Error('private QA session required')
const out = (f, value) => fs.writeFileSync(path.join(dir, f), value)
app.setName('Doubao Input QA')
app.setDesktopName('chatgpt.desktop')
let w
app.whenReady().then(() => {
  session.defaultSession.webRequest.onBeforeRequest((d, done) => {
    done({ cancel: !d.url.startsWith('file:') && !d.url.startsWith('data:') })
  })
  w = new BrowserWindow({width:760,height:400,show:true,title:'Local typing QA',
    autoHideMenuBar:true,webPreferences:{sandbox:true,nodeIntegration:false,contextIsolation:true}})
  w.webContents.setWindowOpenHandler(() => ({action:'deny'}))
  w.webContents.on('console-message', (event,...args) => {
    const msg=event.message || args[1]
    if (typeof msg!=='string' || !msg.startsWith('QA:'))return
    const data=JSON.parse(msg.slice(3))
    fs.appendFileSync(path.join(dir,'editor-events.jsonl'),JSON.stringify(data)+'\n')
    if(data.type==='snapshot'||data.type==='input'||data.type==='selectionchange'||data.type==='ready'){
      out('editor-text',data.text)
      out('editor-cursor',String(data.cursor))
    }
    if(data.type==='ready')out('editor.ready','ok')
  })
  w.webContents.once('did-finish-load',()=>{w.show();w.focus();w.webContents.focus()})
  w.on('blur',()=>fs.appendFileSync(path.join(dir,'focus-events'),'blur\n'))
  w.on('focus',()=>fs.appendFileSync(path.join(dir,'focus-events'),'focus\n'))
  w.on('closed',()=>app.quit())
  w.loadFile(path.join(__dirname,'editor.html'),{query:{mode:process.env.DBA_EDITOR_CASE||'typing'}})
})
