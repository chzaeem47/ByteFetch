import React,{useState,useEffect} from 'react'
import {job,request,size} from './api'
import ZipExplorer from './ZipExplorer'
export function BrowserTool({github}) { return github ? <LegacyBrowserTool github={true}/> : <ZipExplorer/> }
function LegacyBrowserTool({github}) {
 const [url,U]=useState(''),[path,P]=useState(''),[entries,E]=useState([]),[busy,B]=useState(false),[status,S]=useState('')
 async function work(mode,selected){
   B(true);S('Working…')
   try {
     let output
     if(mode==='list'){
       E([])
       output=await job(github?{action:'github',mode,url,...(selected?{path:selected}:{})}:{action:'explore',url,...(selected?{prefix:selected}:{})})
       const items=[]
       for(const line of output.split('\n')){
         const match=github?line.match(/^\[(FILE|DIR)\]\s+(.+)$/):line.match(/^\s*\d+\s+\d+\s{2}(.+)$/)
         if(match){const name=github?match[2]:match[1];items.push({name,folder:github?match[1]==='DIR':name.endsWith('/')})}
       }
       E(items);S(output.split('\n').filter(s=>/^(Shown|Archive size|Payload savings|Entries):/.test(s)).join(' · ')||items.length+' entries')
     }else{
       output=await job({action:github?'github':'extract',mode,url,path:selected})
       S(output.split('\n').filter(s=>/^(Saved in|Files downloaded|Payload savings):/.test(s)).join(' · ')||output.slice(-500))
     }
   } catch(e){S(e.message)} finally{B(false)}
 }
 return <section className="card panel"><form className="form" onSubmit={e=>{e.preventDefault();work('list',path)}}>
 <label>{github?'Public GitHub repository':'Direct ZIP URL'}<input required type="url" value={url} onChange={e=>{U(e.target.value);E([])}} placeholder={github?'https://github.com/owner/repository':'https://example.org/archive.zip'}/></label>
 <label>{github?'Repository path':'Path or prefix inside the archive'}<input value={path} onChange={e=>P(e.target.value)} placeholder="Leave empty to browse the root"/></label>
 <div className="line"><button className="blue" disabled={busy}>Browse</button>{['file','folder'].map(m=><button type="button" key={m} disabled={busy||!path||!url} onClick={()=>work(m,path)}>Download {m}</button>)}</div></form>
 <p role="status" className="notice">{status||'Choose a source to browse its contents.'}</p><div className="list">{entries.map((x,i)=><div className="entry" key={i}><span>{x.folder?'▸ ':''}{x.name}</span><div className="line">{x.folder&&<button disabled={busy} onClick={()=>{P(x.name);work('list',x.name)}}>Open</button>}<button disabled={busy} onClick={()=>work(x.folder?'folder':'file',x.name)}>Download</button></div></div>)}</div></section>
}
export function Media({cut}) {
 const [file,F]=useState(null),[target,T]=useState('200KB'),[before,V]=useState(''),[after,A]=useState(''),[busy,B]=useState(false),[status,S]=useState('')
 useEffect(()=>{if(!file||!file.type.startsWith('image/')){V('');return}const u=URL.createObjectURL(file);V(u);return ()=>URL.revokeObjectURL(u)},[file])
 useEffect(()=>()=>{if(after)URL.revokeObjectURL(after)},[after])
 function choose(f){if(!f||busy)return;F(f);A('');S('')}
 const ext=cut?'png':file?.name.toLowerCase().endsWith('.pdf')?'pdf':'jpg'
 const suffix=(cut?'-cutout.':'-compressed.')+ext
 async function process(){
   B(true);A('');S('Copying file into your local workspace…')
   try{
     const type=file.name.split('.').pop().toLowerCase()
     const response=await request('/api/upload',{method:'POST',headers:{'X-Extension':type},body:file})
     const {name}=await response.json()
     S(cut?'Detecting the foreground on your CPU…':'Finding a size within your target…')
     await job({action:cut?'remove-bg':'compress',name,...(cut?{}:{target})})
     const result=await request('/api/result/'+name.split('.')[0]+suffix)
     const blob=await result.blob();A(URL.createObjectURL(blob));S(size(file.size)+' → '+size(blob.size))
   }catch(e){S(e.message)}finally{B(false)}
 }
 return <section className="card panel form"><label className="drop" onDragOver={e=>e.preventDefault()} onDrop={e=>{e.preventDefault();choose(e.dataTransfer.files[0])}}>Drop a file or choose from this computer<input type="file" disabled={busy} accept={cut?'image/jpeg,image/png,image/webp':'image/jpeg,application/pdf'} onChange={e=>choose(e.target.files[0])}/><small>{cut?'JPEG, PNG or WebP':'JPEG or scanned PDF'} · Up to 64 MiB · Local processing</small></label>
 {file&&<strong>{file.name} · {size(file.size)}</strong>}{!cut&&<label>Maximum output size<input value={target} onChange={e=>T(e.target.value)} placeholder="200KB or 1MB"/></label>}
 <div className="line"><button className="blue" disabled={!file||busy} onClick={process}>{cut?'Remove background':'Compress file'}</button>{after&&<a href={after} download={file.name.replace(/\.[^.]+$/,'')+suffix}>Save result</a>}</div><p role="status">{status}</p>
 <div className="pair">{before&&<figure><img src={before} alt="Original photograph"/><figcaption>Original</figcaption></figure>}{after&&ext!=='pdf'&&<figure><img src={after} alt="Processed photograph"/><figcaption>{cut?'Transparent background':'Compressed'}</figcaption></figure>}</div></section>
}
