import React,{useEffect,useState} from 'react'
import {job,size} from './api'
export default function FilesTool(){
  const [files,F]=useState([]),[query,Q]=useState(''),[busy,B]=useState(false),[status,S]=useState(''),[page,P]=useState(0),[loaded,L]=useState(false)
  async function refresh(){
    B(true);S('Reading downloaded files…')
    try{const rows=JSON.parse(await job({action:'files-list'}));if(!Array.isArray(rows))throw Error('Invalid file list');F(rows.sort((a,b)=>a.path.localeCompare(b.path)));P(0);L(true);S('')}
    catch(e){S(e.message)}finally{B(false)}
  }
  useEffect(()=>{refresh()},[])
  async function remove(file){
    if(!window.confirm('Permanently delete "'+file.path+'"? This removes the local file, not its history record.'))return
    B(true);S('Deleting '+file.path+'…')
    try{await job({action:'files-delete',path:file.path});F(prev=>prev.filter(f=>f.path!==file.path));P(0);S('Deleted '+file.path)}
    catch(e){S(e.message)}finally{B(false)}
  }
  const filtered=files.filter(f=>f.path.toLowerCase().includes(query.trim().toLowerCase()))
  return <section className="card panel">
    <div className="bf-metrics"><div><small>Downloaded files</small><strong>{loaded?files.length:'—'}</strong></div><div><small>File sizes total</small><strong>{loaded?size(files.reduce((sum,f)=>sum+f.bytes,0)):'—'}</strong></div></div>
    <div className="bf-toolbar"><input className="bf-search" placeholder="Search downloaded files…" value={query} onChange={e=>{Q(e.target.value);P(0)}}/><button className="outline" disabled={busy} onClick={refresh}>Refresh</button></div>
    {status&&<p role="status" className="notice">{status}</p>}
    <div className="bf-list">{filtered.slice(page*100,page*100+100).map(f=><div className="bf-row" key={f.path}>
      <div className="bf-file"><span aria-hidden="true">▤</span><div><strong>{f.path.split('/').pop()}</strong><small>{f.path} · {size(f.bytes)}</small></div></div>
      <button className="bf-danger" disabled={busy} onClick={()=>remove(f)}>Delete</button>
    </div>)}
    {!filtered.length&&<p className="empty">{busy?'Reading files…':loaded?'No matching downloaded files.':'File list unavailable.'}</p>}</div>
    <div className="bf-toolbar"><small>{filtered.length} matching files</small><button disabled={!page||busy} onClick={()=>P(page-1)}>Previous</button><button disabled={(page+1)*100>=filtered.length||busy} onClick={()=>P(page+1)}>Next</button></div>
  </section>
}
