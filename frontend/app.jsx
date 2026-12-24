import React, { useEffect, useRef, useState } from 'react'
import { createRoot } from 'react-dom/client'
import Wave from './Wave'
import { BrowserTool, Media } from './Tools'
import FilesTool from './FilesTool'
import { request, job, size } from './api'
import './style.css'
const nav = ['Downloads', 'History', 'ZIP explorer', 'GitHub folders', 'Compress files', 'Remove background', 'My Files']
const icons = ['↓', '◷', '▤', '⑂', '⇲', '◩', '▱']
const Brand = () => <div className="brand"><i className="brandmark">⇣</i><div>Byte<span>Fetch</span></div></div>
function useQueue() {
  const [queue, Q] = useState([]), [samples, H] = useState([]), [rates, R] = useState({}), [online, O] = useState('Connecting')
  useEffect(() => {
    let alive = true, timer, previous = null
    async function poll() {
      try {
        const rows = await (await request('/api/queue')).json(), now = performance.now()
        if (!alive) return
        const next = {}, dt = previous ? (now - previous.time) / 1000 : 0
        for (const row of rows) {
          const old = previous?.rows.get(row.id)
          next[row.id] = old && dt > 0 && (old.state === 'running' || row.state === 'running' || (row.state === 'done' && old.state !== 'done')) ? Math.max(0, row.bytes - old.bytes) / dt : 0
        }
        const rate = Object.values(next).reduce((a, b) => a + b, 0)
        previous = { time: now, rows: new Map(rows.map(r => [r.id, r])) }
        H(prev => [...prev.filter(p => now - p.time <= 45000), { time: now, rate }])
        Q(rows); R(next); O('Connected')
      } catch { if (alive) { O('Reconnecting'); R({}); H([]); previous = null } }
      if (alive) timer = setTimeout(poll, 800)
    }
    poll(); return () => { alive = false; clearTimeout(timer) }
  }, [])
  return { queue, samples, rates, online }
}
function App() {
  const { queue, samples, rates, online } = useQueue()
  const [page, P] = useState(0), [mobile, M] = useState(false), [tab, T] = useState('All'), [search, S] = useState(''), [message, N] = useState('')
  const [url, U] = useState(''), [name, F] = useState(''), [limit, L] = useState(() => localStorage.limit || ''), [adding, A] = useState(false), [running, R] = useState(false)
  const [totals, Z] = useState(() => { try { return JSON.parse(localStorage.sizes || '{}') } catch { return {} } })
  const dialog = useRef(null)
  const active = queue.filter(r => r.state === 'running'), waiting = queue.filter(r => r.state === 'queued')
  const rate = samples.at(-1)?.rate || 0
  async function action(fields) { try { return await job(fields) } catch (e) { N(e.message); return null } }
  async function add(e) {
    e.preventDefault(); A(true)
    try {
      const filename = name.trim() || decodeURIComponent(new URL(url).pathname.split('/').pop() || 'download')
      const result = await job({ action: 'add', url, name: filename }), id = result.match(/#(\d+)/)?.[1]
      dialog.current.close(); N('Added ' + filename); U(''); F('')
      if (id) job({ action: 'probe', url }).then(out => {
        const match = out.match(/^Size:\s*(\d+) bytes/m)
        if (match) Z(prev => { const next = { ...prev, [id]: { name: filename, bytes: Number(match[1]) } }; localStorage.sizes = JSON.stringify(next); return next })
      }).catch(() => { })
    } catch (e) { N(e.message) } finally { A(false) }
  }
  async function start() {
    if (limit && (!Number.isInteger(+limit) || +limit < 16 || +limit > 1048576)) { N('Enter 16–1048576 KiB/s or leave the limit empty.'); return }
    R(true); N('Processing queue…')
    const result = await action({ action: 'run', ...(limit ? { limit } : {}) })
    if (result !== null) N('Queue processing finished.')
    R(false)
  }
  const statuses = { All: () => true, Active: r => r.state === 'running', Queued: r => r.state === 'queued', Paused: r => r.state === 'paused' }
  const history = page === 1
  const rows = queue.filter(r => history ? ['done', 'failed', 'cancelled'].includes(r.state) : statuses[tab](r)).filter(r => r.name.toLowerCase().includes(search.toLowerCase()))
  function navigate(i) { P(i); M(false); S(''); T('All'); N('') }
  return <><div className="topbar"><Brand /><button aria-label="Open menu" onClick={() => M(!mobile)}>☰</button></div>
    {mobile && <div onClick={() => M(false)} style={{ position: 'fixed', inset: 0, background: '#192e5055', zIndex: 7 }} />}
    <aside style={mobile ? { display: 'flex' } : undefined}><Brand />{[0, 1, 6, 2, 3, 4, 5].map(i => [nav[i], i]).map(([n, i]) => <React.Fragment key={n}>{[0, 2].includes(i) && <label>{i ? 'TOOLS' : 'WORKSPACE'}</label>}<button className={page === i ? 'sel' : ''} onClick={() => navigate(i)}><b aria-hidden="true">{icons[i]}</b>{n}</button></React.Fragment>)}<div className="foot"><b>{online}</b>ByteFetch · Ubuntu</div></aside>
    <main><header><div><h1>{nav[page]}</h1><p>{page === 0 ? active.length + ' active · ' + waiting.length + ' queued' : page === 1 ? 'Completed, cancelled and failed downloads' : page === 2 ? 'Download individual files or folders from a remote ZIP.' : page === 3 ? 'Browse and save a public repository folder.' : page === 4 ? 'Choose a maximum size for a JPEG or scanned PDF.' : page === 6 ? 'Browse and manage files saved in downloads.' : 'Save a full-resolution transparent PNG locally.'}</p></div>
      {page === 0 && <button className="blue" onClick={() => dialog.current.showModal()}>＋ New download</button>}</header>
      {message && <div className="notice" role="status">{message}</div>}
      {page === 0 && <><div className="hero"><section className="card"><div className="spread"><div><div id="speedlabel">Download speed</div><div className="value">{size(rate)}<span>/s</span></div></div><small>Live · 45s history</small></div><Wave samples={samples} /></section>
        <section className="card stat"><div><span>Active workers</span><b>{active.length} / 4</b></div><label>Shared limit (KiB/s)<input style={{ width: '100%', marginTop: 5 }} type="number" min="16" max="1048576" placeholder="Unlimited" value={limit} disabled={running || active.length > 0} onChange={e => { L(e.target.value); localStorage.limit = e.target.value }} /></label>
          <button className="outline" disabled={running || active.length > 0 || !waiting.length} onClick={start}>{running ? 'Processing…' : 'Start queue'}</button></section></div></>}
      {page <= 1 && <section className="card"><div className="tabs">{!history && Object.keys(statuses).map(k => <button className={k === tab ? 'active' : ''} onClick={() => T(k)} key={k}>{k}</button>)}<input aria-label="Search downloads" placeholder="Search files…" value={search} onChange={e => S(e.target.value)} /></div>
        {rows.map(r => {
          const total = r.state === 'done' ? r.bytes : totals[r.id]?.name === r.name ? totals[r.id].bytes : 0
          const percent = total ? Math.min(100, r.bytes / total * 100) : null
          return <div className="queueitem" key={r.id}><div><strong>{r.name}</strong><small>{size(r.bytes)}{total ? ' / ' + size(total) : ''}</small></div>
            <div><small>{r.state} {percent !== null ? '· ' + percent.toFixed(0) + '%' : ''} {r.state === 'running' ? '· ' + size(rates[r.id] || 0) + '/s' : ''}</small>{percent !== null && <div className="bar"><div style={{ width: percent + '%' }} /></div>}</div>
            <select aria-label={'Priority for ' + r.name} value={r.priority} disabled={['done', 'cancelled'].includes(r.state)} onChange={e => action({ action: 'priority', id: String(r.id), level: e.target.value })}>{['high', 'medium', 'low'].map(v => <option key={v}>{v}</option>)}</select>
            <div className="line">{['running', 'queued', 'paused', 'failed'].includes(r.state) && <><button onClick={() => action({ action: ['paused', 'failed'].includes(r.state) ? 'resume' : 'pause', id: String(r.id) })}>{['paused', 'failed'].includes(r.state) ? 'Requeue' : 'Pause'}</button><button onClick={() => action({ action: 'cancel', id: String(r.id) })}>Cancel</button></>}</div></div>
        })}
        {!rows.length && <div className="empty">{online === 'Reconnecting' ? 'Waiting for local engine…' : history ? 'No matching history.' : 'No downloads in this view.'}</div>}</section>}
      {page === 6 ? <FilesTool /> : page === 2 || page === 3 ? <BrowserTool github={page === 3} key={page} /> : page >= 4 ? <Media cut={page === 5} key={page} /> : null}
    </main><dialog ref={dialog}><form onSubmit={add} className="form"><div className="spread"><h2>New download</h2><button type="button" onClick={() => dialog.current.close()}>Close</button></div><label>Direct URL<input type="url" required pattern="https?://.+" value={url} onChange={e => U(e.target.value)} /></label><label>Filename (optional)<input value={name} onChange={e => F(e.target.value)} /></label><button className="blue" disabled={adding}>{adding ? 'Adding…' : 'Add to queue'}</button>{message && <p role="status">{message}</p>}</form></dialog></>
}
createRoot(document.querySelector('#root')).render(<App />)
