import React, {useState, useMemo} from 'react'
import {job,size} from './api'

export function parseZip(output) {
  const entries = []
  for (const line of output.split(/\r?\n/)) {
    const match = line.match(/^[ \t]*(\d+)[ \t]+(\d+)[ \t]{2}(.+)$/)
    if (!match) continue
    const name = match[3]
    entries.push({name, packed:Number(match[1]), original:Number(match[2]), folder:name.endsWith('/')})
  }
  const number = label => Number(output.match(new RegExp('^'+label+': (\\d+)', 'm'))?.[1] || 0)
  const shown = output.match(/^Shown: (\d+) of (\d+)/m)
  if (!shown || entries.length !== Number(shown[1]) || Number(shown[1]) !== Number(shown[2]))
    throw Error('Incomplete archive listing: parsed '+entries.length+' entries. Please retry.')
  return {entries, archive:number('Archive size'), payload:number('Range payload'), count:number('Entries')}
}

export function folderEntries(entries, prefix) {
  const children = new Map()
  for (const entry of entries) {
    if (!entry.name.startsWith(prefix) || entry.name === prefix) continue
    const rest = entry.name.slice(prefix.length)
    const slash = rest.indexOf('/')
    if (slash >= 0) {
      const name = prefix + rest.slice(0,slash+1)
      children.set(name,{name,folder:true})
    } else {
      children.set(entry.name,entry)
    }
  }
  return [...children.values()].sort((a,b)=>Number(b.folder)-Number(a.folder)||a.name.localeCompare(b.name))
}

export default function ZipExplorer(){
  const [url,U] = useState(''), [archive,A] = useState(null), [prefix,P] = useState('')
  const [search,S] = useState(''), [busy,B] = useState(false), [status,N] = useState(''), [page,Q] = useState(0)
  const children = useMemo(()=>{
    if (!archive) return []
    const q=search.trim().toLowerCase()
    return q?archive.entries.filter(e=>e.name.toLowerCase().includes(q)):folderEntries(archive.entries,prefix)
  },[archive,prefix,search])
  const navigate = path=>{P(path);S('');Q(0)}
  async function browse(e){
    e.preventDefault(); B(true); A(null); navigate(''); N('Reading archive directory via HTTP ranges…')
    try{
      const data=parseZip(await job({action:'explore',url:url.trim()}))
      A({...data,url:url.trim()}); N('Archive opened. Choose a file or folder to download.')
    }catch(e){N(e.message)}finally{B(false)}
  }
  async function download(entry){
    if(!archive)return
    B(true);N('Downloading '+entry.name+'…')
    try{
      const output=await job({action:'extract',mode:entry.folder?'folder':'file',url:archive.url,path:entry.name})
      N(output.trim()||'Extraction complete. See My Files.')
    }catch(e){N(e.message)}finally{B(false)}
  }
  return <section className="card panel">
    <form className="form" onSubmit={browse}>
      <label>Direct ZIP URL<input type="url" required value={url} disabled={busy} onChange={e=>{U(e.target.value);A(null);navigate('');N('')}} placeholder="https://example.org/archive.zip"/></label>
      <button className="blue" disabled={busy}>{busy?'Working…':'Browse archive'}</button>
    </form>
    {archive&&<>
      <div className="bf-metrics">
        <div><small>Full archive</small><strong>{size(archive.archive)}</strong></div>
        <div><small>Exploration payload</small><strong>{size(archive.payload)}</strong></div>
        <div><small>Exploration savings</small><strong>{archive.archive?Math.max(0,(1-archive.payload/archive.archive)*100).toFixed(2)+'%':'—'}</strong></div>
        <div><small>Discovered entries</small><strong>{archive.count.toLocaleString()}</strong></div>
      </div>
      <div className="bf-toolbar">
        <button disabled={busy||!prefix} onClick={()=>navigate(prefix.replace(/[^/]+\/$/,''))}>← Back</button>
        <button disabled={busy||!prefix} onClick={()=>navigate('')}>Root</button>
        <span className="bf-path">{prefix||'Archive root'}</span>
        {!!prefix&&<button disabled={busy} onClick={()=>download({name:prefix,folder:true})}>Download this folder</button>}
      </div>
      <input className="bf-search" placeholder="Search all archive files…" value={search} onChange={e=>{S(e.target.value);Q(0)}}/>
      <div className="bf-list">
        {children.slice(page*100,page*100+100).map(entry=><div className="bf-row" key={entry.name}>
          <div className="bf-file"><span aria-hidden="true">{entry.folder?'▱':'▤'}</span><div><strong>{search?entry.name:entry.name.slice(prefix.length).replace(/\/$/,'')}</strong>{!entry.folder&&<small>{size(entry.original)} · {size(entry.packed)} packed</small>}</div></div>
          <div className="line">{entry.folder&&<button disabled={busy} onClick={()=>navigate(entry.name)}>Open</button>}<button disabled={busy} onClick={()=>download(entry)}>Download</button></div>
        </div>)}
        {!children.length&&<p className="empty">No matching entries.</p>}
      </div>
      <div className="bf-toolbar"><small>{children.length} items{search?' matching search':' in this folder'}</small><button disabled={!page||busy} onClick={()=>Q(page-1)}>Previous</button><button disabled={(page+1)*100>=children.length||busy} onClick={()=>Q(page+1)}>Next</button></div>
    </>}
    <pre role="status" className="notice bf-output">{status||'Paste a direct ZIP link to begin.'}</pre>
  </section>
}
