#!/usr/bin/env python3
"""Apply ByteFetch ZIP Explorer and My Files upgrade from the project root."""
from pathlib import Path
import tempfile
import shutil
import sys

root = Path.cwd()
paths = ['src/api.cpp', 'frontend/app.jsx', 'frontend/Tools.jsx', 'frontend/api.js', 'frontend/style.css']
if not all((root / p).is_file() for p in paths):
    sys.exit("Run from ~/ByteFetch; required source files not found.")
if any((root / p).exists() for p in ['frontend/ZipExplorer.jsx', 'frontend/FilesTool.jsx']):
    sys.exit("Upgrade files already exist; stopping to avoid overwriting them.")
src = {p: (root/p).read_text() for p in paths}
def replace(s, old, new):
    if s.count(old) != 1:
        raise ValueError("Expected source marker not found exactly once: " + old[:100])
    return s.replace(old, new, 1)

helpers = r'''
// Local file management: do not traverse hidden paths or symlinks.
bool visiblePart(const string& part) {
    return !part.empty() && part.front() != '.' &&
           !part.ends_with(".part") && !part.ends_with(".tmp") &&
           part.find('\0') == string::npos;
}
bool visiblePath(const fs::path& path) {
    if (path.empty() || path.is_absolute()) return false;
    for (const auto& part : path)
        if (!visiblePart(part.string())) return false;
    return true;
}

json localFiles() {
    json rows = json::array();
    const fs::path root("downloads");
    if (!fs::exists(root)) return rows;
    if (fs::is_symlink(root) || !fs::is_directory(root))
        throw invalid_argument("Unsafe downloads directory");
    error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    if (ec) throw runtime_error("Cannot read downloads directory");
    for (; it != end; it.increment(ec)) {
        if (ec) throw runtime_error("Cannot read all download files");
        auto rel = it->path().lexically_relative(root);
        auto st = it->symlink_status(ec);
        if (ec) throw runtime_error("Cannot inspect download file");
        if (!visiblePath(rel) || fs::is_symlink(st)) {
            it.disable_recursion_pending();
            continue;
        }
        if (!fs::is_regular_file(st)) continue;
        auto bytes = it->file_size(ec);
        if (ec) throw runtime_error("Cannot read download file size");
        rows.push_back({{"path", rel.generic_string()}, {"bytes", bytes}});
        if (rows.size() > 20000) throw runtime_error("Too many files to display");
    }
    if (ec) throw runtime_error("Cannot read all download files");
    return rows;
}

struct LocalFd {
    int fd;
    explicit LocalFd(int value): fd(value) {}
    ~LocalFd() { if (fd >= 0) close(fd); }
    LocalFd(const LocalFd&) = delete;
    LocalFd& operator=(const LocalFd&) = delete;
    void reset(int value) { if (fd >= 0) close(fd); fd = value; }
};
void deleteLocalFile(const string& name) {
    fs::path rel(name);
    if (!visiblePath(rel) || name.find('\0') != string::npos)
        throw invalid_argument("Invalid download file path");
    LocalFd dir(open("downloads", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (dir.fd < 0) throw runtime_error("Downloads directory unavailable");
    for (const auto& component : rel.parent_path()) {
        int next = openat(dir.fd, component.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0) throw invalid_argument("Unsafe or missing download folder");
        dir.reset(next);
    }
    auto leaf = rel.filename().string();
    struct stat st{};
    if (fstatat(dir.fd, leaf.c_str(), &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode))
        throw invalid_argument("Only existing regular downloaded files can be deleted");
    if (unlinkat(dir.fd, leaf.c_str(), 0))
        throw runtime_error("Could not delete download file");
}

json localFileJob(const Args& args) {
    try {
        if (args[0] == "files-list")
            return {{"state","done"},{"output",localFiles().dump(-1,' ',false,json::error_handler_t::replace)},{"truncated",false}};
        deleteLocalFile(args.at(1));
        return {{"state","done"},{"output","Deleted " + args.at(1)},{"truncated",false}};
    } catch (const exception& e) {
        return {{"state","failed"},{"output",e.what()},{"truncated",false}};
    }
}
'''
api = src['src/api.cpp']
api = replace(api, '#include <map>', '#include <map>\n#include <vector>\n#include <mutex>\n#include <stdexcept>\n#include <cerrno>')
api = replace(api, 'Args command(const json& body) {', helpers + '\nArgs command(const json& body) {')
api = replace(api, 'string a = get("action");', 'string a = get("action");\n\n    if (a == "files-list") return {a};\n    if (a == "files-delete") return {a, get("path")};')
api = replace(api, 'json execute(Args v) {', '''json execute(Args v) {
    if (v[0] == "files-list" || v[0] == "files-delete") return localFileJob(v);
    const size_t outputLimit = v[0] == "explore" || v[0] == "github" ? 8 * 1024 * 1024 : 262144;''')
api = replace(api, 'out.size() + n <= 262144', 'out.size() + static_cast<size_t>(n) <= outputLimit')
api = replace(api, 'if (\n                    active >= 4 ||', '''if (args[0] == "files-delete" && active != 0) {
                    return send(409, {{"error","Wait for active ByteFetch operations to finish before deleting a file"}});
                }

                if (
                    active >= 4 ||''')
api = replace(api, '''jobs.emplace(
                    ++next,
                    async(
                        launch::async,
                        execute,
                        move(args)
                    ).share()
                );''', '''if (args[0] == "files-delete") {
                    // Run under the API mutex so no new API operation starts during deletion.
                    promise<json> completed;
                    completed.set_value(localFileJob(args));
                    jobs.emplace(++next, completed.get_future().share());
                } else {
                    jobs.emplace(
                        ++next,
                        async(launch::async, execute, move(args)).share()
                    );
                }''')
src['src/api.cpp'] = api
app = src['frontend/app.jsx']
app = replace(app, "import { BrowserTool, Media } from './Tools'", "import { BrowserTool, Media } from './Tools'\nimport FilesTool from './FilesTool'")
app = replace(app, "'Compress files', 'Remove background']", "'Compress files', 'Remove background', 'My Files']")
app = replace(app, "'⇲', '◩']", "'⇲', '◩', '▱']")
app = replace(app, 'nav.map((n, i) =>', '[0, 1, 6, 2, 3, 4, 5].map(i => [nav[i], i]).map(([n, i]) =>')
app = replace(app, "page === 4 ? 'Choose a maximum size for a JPEG or scanned PDF.' : 'Save", "page === 4 ? 'Choose a maximum size for a JPEG or scanned PDF.' : page === 6 ? 'Browse and manage files saved in downloads.' : 'Save")
app = replace(app, '{page === 2 || page === 3 ? <BrowserTool', '{page === 6 ? <FilesTool /> : page === 2 || page === 3 ? <BrowserTool')
src['frontend/app.jsx'] = app
tools = src['frontend/Tools.jsx']
tools = replace(tools, "export function BrowserTool({github})", "function LegacyBrowserTool({github})")
tools = replace(tools, "import {job,request,size} from './api'", "import {job,request,size} from './api'\nimport ZipExplorer from './ZipExplorer'\nexport function BrowserTool({github}) { return github ? <LegacyBrowserTool github={true}/> : <ZipExplorer/> }")
src['frontend/Tools.jsx'] = tools
js = src['frontend/api.js']
js = replace(js, "if (result.state === 'done') return result.output", """if (result.state === 'done') {
      if (result.truncated) throw Error('Response exceeded the listing limit. Try a smaller archive or folder.')
      return result.output
    }""")
src['frontend/api.js'] = js
src['frontend/ZipExplorer.jsx'] = r'''import React, {useState, useMemo} from 'react'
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
'''
src['frontend/FilesTool.jsx'] = r'''import React,{useEffect,useState} from 'react'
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
'''
src['frontend/style.css'] += '''
/* ByteFetch archive and file manager */
.bf-metrics{display:grid;grid-template-columns:repeat(auto-fit,minmax(145px,1fr));gap:12px;margin:20px 0}
.bf-metrics>div{padding:16px;border:1px solid #dae6f3;background:#f7faff;border-radius:14px}
.bf-metrics small,.bf-file small{display:block;margin-bottom:5px}
.bf-metrics strong{display:block;font-size:21px;color:var(--b)}
.bf-toolbar{display:flex;align-items:center;gap:8px;flex-wrap:wrap;margin:12px 0}
.bf-path{flex:1;min-width:110px;overflow-wrap:anywhere;font-size:13px;color:var(--g)}
.bf-search{flex:1;min-width:130px;width:100%;margin:8px 0}
.bf-list{max-height:480px;overflow:auto}
.bf-row{display:flex;align-items:center;justify-content:space-between;gap:10px;padding:14px 4px;border-top:1px solid #dae6f3}
.bf-file{display:flex;align-items:center;gap:12px;min-width:0}
.bf-file>span{color:var(--b);font-size:24px}
.bf-file>div{min-width:0}
.bf-file strong,.bf-file small{overflow-wrap:anywhere}
.bf-file small{margin:4px 0 0}
.bf-danger{color:#be283a;background:#fff1f3}
.bf-danger:hover{color:#a51d30;background:#ffe2e7}
.bf-output{white-space:pre-wrap;overflow-wrap:anywhere;max-height:250px;overflow:auto}
@media(max-width:620px){.bf-row{align-items:start}.bf-row .line{flex-direction:column}.bf-metrics{grid-template-columns:1fr 1fr}}
'''
backup = Path(tempfile.mkdtemp(prefix="bytefetch-upgrade-backup-", dir=Path.home()))
for p in paths:
    (backup/p).parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(root/p, backup/p)
written=[]
try:
    for p,content in src.items():
        (root/p).write_text(content)
        written.append(p)
except Exception:
    for p in written:
        if p in paths: shutil.copy2(backup/p,root/p)
        else: (root/p).unlink(missing_ok=True)
    raise
print("ByteFetch source upgraded. Original files backed up to", backup)
print("Rebuild the C++ and frontend using scripts/launch.sh after stopping ByteFetch.")
