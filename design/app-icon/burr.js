// The six-piece burr seen along (1,1,1): boxes -> merged visible faces -> SVG paths
// boxes: [x0,x1,y0,y1,z0,z1,id]; integer cells. Returns [{id,dir,loops:[[ [x,y].. ]]}]
exports.faces=function(boxes){
 const own=new Map(),K=(x,y,z)=>x+','+y+','+z;let lo=99,hi=-99;
 for(const[a,b,c,d,e,f,id]of boxes)for(let x=a;x<b;x++)for(let y=c;y<d;y++)for(let z=e;z<f;z++){if(!own.has(K(x,y,z)))own.set(K(x,y,z),id);lo=Math.min(lo,x,y,z);hi=Math.max(hi,x+1,y+1,z+1)}
 // a face of cell c facing dir is split in 2 triangles; the nearest triangle at each place wins
 const P=(x,y,z)=>[x-y,(x+y)-2*z]; // screen: right = x-y, down = x+y-2z  (scaled later)
 const best=new Map();
 for(const[k,id]of own){const[x,y,z]=k.split(',').map(Number);
  const F={x:[[x+1,y,z],[x+1,y+1,z],[x+1,y+1,z+1],[x+1,y,z+1]],y:[[x,y+1,z],[x+1,y+1,z],[x+1,y+1,z+1],[x,y+1,z+1]],z:[[x,y,z+1],[x+1,y,z+1],[x+1,y+1,z+1],[x,y+1,z+1]]};
  for(const d in F){const q=F[d];// split along the diagonal that is vertical/edge-aligned on the triangular grid
   const near=q[2],far=q[0],s1=q[1],s2=q[3];// near-far diagonal lies on the grid
   for(const s of[s1,s2]){const t=[near,far,s],c=t.map(p=>P(...p)),key=c.reduce((a,p)=>[a[0]+p[0],a[1]+p[1]],[0,0]).join();const depth=t.reduce((a,p)=>a+p[0]+p[1]+p[2],0);
    const o=best.get(key);if(!o||o.depth<depth)best.set(key,{depth,id,d,plane:q[0]['xyz'.indexOf(d)],c})}}}
 const g=new Map();for(const t of best.values()){const k=t.id+'|'+t.d+'|'+t.plane;(g.get(k)||g.set(k,[]).get(k)).push(t)}
 const loops=ts=>{const E=new Map();for(const t of ts){let c=t.c;const A=(c[1][0]-c[0][0])*(c[2][1]-c[0][1])-(c[1][1]-c[0][1])*(c[2][0]-c[0][0]);if(A<0)c=[c[0],c[2],c[1]];for(let i=0;i<3;i++){const a=c[i].join(),b=c[(i+1)%3].join();if(E.has(b+'>'+a))E.delete(b+'>'+a);else E.set(a+'>'+b,[a,b])}}
  const out=[],from=new Map();for(const[a,b]of E.values())(from.get(a)||from.set(a,[]).get(a)).push(b);
  while([...from.values()].some(v=>v.length)){const st=[...from].find(([,v])=>v.length)[0];let l=[st],c=st;for(;;){const o=from.get(c);let n;if(o.length===1||l.length<2)n=o.pop();else{const p=l[l.length-2].split(',').map(Number),q=c.split(',').map(Number),ang=b=>{const r=b.split(',').map(Number),a1=Math.atan2(q[1]-p[1],q[0]-p[0]),a2=Math.atan2(r[1]-q[1],r[0]-q[0]);return((a2-a1+Math.PI*3)%(Math.PI*2))};o.sort((u,v)=>ang(u)-ang(v));n=o.pop()}if(n===st)break;l.push(n);c=n}
   let p=l.map(s=>s.split(',').map(Number));p=p.filter((v,i)=>{const a=p[(i+p.length-1)%p.length],b=p[(i+1)%p.length],S3=1;return Math.abs((v[0]-a[0])*(b[1]-v[1])-(v[1]-a[1])*(b[0]-v[0]))>1e-9});out.push(p)}
  return out};
 return{faces:[...g].map(([k,ts])=>({id:k.split('|')[0],dir:k.split('|')[1],loops:loops(ts)})),outline:loops([...best.values()])}};
const SX=Math.sqrt(3)/2,SY=.5;exports.xy=p=>[p[0]*SX,p[1]*SY];
exports.burr=(len,split=true)=>{const L=len/2,b=[];// pairs: X beside in y, Y beside in z, Z beside in x
 const add=(id,a)=>b.push([...a,id]);
 for(const s of[0,1]){const u=s?0:-2,v=s?2:0,n=split?s:'';add('X'+n,[-L,L,u,v,-1,1]);add('Y'+n,[-1,1,-L,L,u,v]);add('Z'+n,[u,v,-1,1,-L,L])}return b};
