// Build the terminal mark from simple vector geometry for an Explorer icon.
const fs=require("fs");
const sizes=[16,24,32,48,64];
const header=Buffer.alloc(6+16*sizes.length);
header.writeUInt16LE(1,2);header.writeUInt16LE(sizes.length,4);
let offset=header.length;
const images=sizes.map((n,k)=>{
 let buf=Buffer.alloc(40+n*n*4+Math.ceil(n/32)*4*n);
 let h=6+16*k;
 header[h]=header[h+1]=n; header.writeUInt16LE(1,h+4);header.writeUInt16LE(32,h+6);
 header.writeUInt32LE(buf.length,h+8);header.writeUInt32LE(offset,h+12);offset+=buf.length;
 buf.writeUInt32LE(40,0);buf.writeUInt32LE(n,4);buf.writeUInt32LE(n*2,8);
 buf.writeUInt16LE(1,12);buf.writeUInt16LE(32,14);buf.writeUInt32LE(n*n*4,20);
 for(let y=0;y<n;y++)for(let x=0;x<n;x++){
   let count=0,line=0;
   for(let j=0;j<8;j++)for(let i=0;i<8;i++){
     let X=32*(x+(i+.5)/8)/n,Y=32*(y+(j+.5)/8)/n;
     if(Math.hypot(Math.max(0,Math.abs(X-16)-7),Math.max(0,Math.abs(Y-16)-7))>8)continue;
     count++;
     function stroke(a,b,c,d){let u=c-a,v=d-b,t=Math.max(0,Math.min(1,((X-a)*u+(Y-b)*v)/(u*u+v*v)));return Math.hypot(a+u*t-X,b+v*t-Y)<1.55}
     if(stroke(8,10,14,16)||stroke(14,16,8,22)||stroke(17,22,24,22))line++;
   }
   let p=40+((n-y-1)*n+x)*4;
   if(count) [227,91,45].forEach((a,i)=>buf[p+i]=Math.round(a+(255-a)*line/count));
   buf[p+3]=Math.round(255*count/64);
 }
 return buf;
});
fs.writeFileSync("desk.ico",Buffer.concat([header,...images]));
