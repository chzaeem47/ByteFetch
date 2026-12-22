import React,{useEffect,useRef} from 'react'
// The upper edge is a 45-second throughput trace. The lighter lines fill the area beneath it.
export default function Wave({samples}) {
  const canvas=useRef(null),latest=useRef(samples)
  latest.current=samples
  useEffect(()=>{
    const element=canvas.current,ctx=element.getContext('2d')
    const reduced=matchMedia('(prefers-reduced-motion: reduce)').matches
    let timer
    function draw(){
      const w=element.clientWidth,h=element.clientHeight,ratio=Math.min(devicePixelRatio,2)
      if(w && h){
        if(element.width!==Math.round(w*ratio)||element.height!==Math.round(h*ratio)){
          element.width=Math.round(w*ratio); element.height=Math.round(h*ratio)
        }
        ctx.setTransform(ratio,0,0,ratio,0,0);ctx.clearRect(0,0,w,h)
        const points=latest.current, now=reduced?(points.at(-1)?.time||performance.now()):performance.now()
        const scale=Math.max(65536,...points.map(p=>p.rate))*1.1
        // A flowing ribbon shows current activity. The separate upper trace plots measured history.
        const intensity=Math.sqrt((points.at(-1)?.rate||0)/scale)
        if(intensity>0){
          const clock=reduced?0:now/1450
          for(let strand=0;strand<38;strand++){
            const depth=strand/37
            ctx.beginPath()
            for(let x=0;x<=w+4;x+=4){
              const phase=x/w*7-clock+depth*.95
              const envelope=.22+.78*Math.sin(Math.PI*x/w)**2
              const amplitude=h*.33*intensity*envelope
              const y=h-4-intensity*h*.24-amplitude*(Math.sin(phase)+.44*Math.sin(phase*1.9-depth))*(1-depth*.55)+depth*intensity*h*.18
              if(x)ctx.lineTo(x,y);else ctx.moveTo(x,y)
            }
            ctx.strokeStyle='rgba(31,114,253,'+(.18+.3*(1-depth))+')'
            ctx.lineWidth=1;ctx.stroke()
          }
        }
        const coords=points.map(p=>[w*(1-(now-p.time)/45000),h-4-(h-10)*p.rate/scale])
        coords.unshift([0,h-4]);coords.push([w,coords.at(-1)[1]])
        for(let layer=20;layer>=0;layer--){
          ctx.beginPath()
          coords.forEach(([x,y],i)=>{
            const height=h-4-y
            const depth=layer/21
            const displaced=y+height*depth*(.77+.17*Math.sin(x/w*7+depth*3))
            if(i)ctx.lineTo(x,displaced);else ctx.moveTo(x,displaced)
          })
          ctx.strokeStyle=layer?'rgba(41,129,252,.23)':'#215bff'
          ctx.lineWidth=layer?1:2.3;ctx.stroke()
        }
      }
      timer=setTimeout(draw,reduced?750:50)
    }
    draw();return ()=>clearTimeout(timer)
  },[])
  return <canvas ref={canvas} className="livewave" aria-label="Download throughput over the last 45 seconds"/>
}
