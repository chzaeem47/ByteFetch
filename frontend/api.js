export async function request(path, options = {}) {
  const response = await fetch(path, {...options, headers: {'X-ByteFetch':'Glacier',...options.headers}})
  if (!response.ok) throw Error((await response.json()).error || response.statusText)
  return response
}
export async function job(fields) {
  const response = await request('/api/jobs',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(fields)})
  const {job:id} = await response.json()
  while (true) {
    const result = await (await request('/api/jobs/'+id)).json()
    if (result.state === 'done') {
      if (result.truncated) throw Error('Response exceeded the listing limit. Try a smaller archive or folder.')
      return result.output
    }
    if (result.state === 'failed') throw Error(result.output || 'Operation failed')
    await new Promise(resolve => setTimeout(resolve,350))
  }
}
export function size(bytes) {
  if (!Number.isFinite(bytes)) return '—'
  const units = ['B','KiB','MiB','GiB','TiB']
  const index = Math.min(4,Math.max(0,Math.floor(Math.log(Math.max(1,bytes))/Math.log(1024))))
  return (bytes/1024**index).toFixed(index?1:0)+' '+units[index]
}
