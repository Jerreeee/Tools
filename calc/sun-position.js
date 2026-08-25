const R=Math.PI/180,D=180/Math.PI;
const LAT=51.185, LON=2.820, TZ=2;           // Middelkerke, CEST
const Y=2026,M=8,DAY=29;
function jd(y,m,d){if(m<=2){y-=1;m+=12;}const A=Math.floor(y/100),B=2-A+Math.floor(A/4);
 return Math.floor(365.25*(y+4716))+Math.floor(30.6001*(m+1))+d+B-1524.5;}
function solar(minLocal){
  const J=jd(Y,M,DAY)+(minLocal-TZ*60)/1440, T=(J-2451545)/36525;
  const L0=(280.46646+T*(36000.76983+T*0.0003032))%360;
  const Mn=357.52911+T*(35999.05029-0.0001537*T);
  const e=0.016708634-T*(0.000042037+0.0000001267*T);
  const C=Math.sin(Mn*R)*(1.914602-T*(0.004817+0.000014*T))+Math.sin(2*Mn*R)*(0.019993-0.000101*T)+Math.sin(3*Mn*R)*0.000289;
  const tl=L0+C, om=125.04-1934.136*T;
  const al=tl-0.00569-0.00478*Math.sin(om*R);
  const e0=23+(26+(21.448-T*(46.815+T*(0.00059-T*0.001813)))/60)/60;
  const oc=e0+0.00256*Math.cos(om*R);
  const dec=Math.asin(Math.sin(oc*R)*Math.sin(al*R))*D;
  const y=Math.tan(oc/2*R)**2;
  const EoT=4*D*(y*Math.sin(2*L0*R)-2*e*Math.sin(Mn*R)+4*e*y*Math.sin(Mn*R)*Math.cos(2*L0*R)-0.5*y*y*Math.sin(4*L0*R)-1.25*e*e*Math.sin(2*Mn*R));
  const tst=(minLocal+EoT+4*LON-60*TZ+1440)%1440;
  const ha=tst/4-180;
  const cz=Math.sin(LAT*R)*Math.sin(dec*R)+Math.cos(LAT*R)*Math.cos(dec*R)*Math.cos(ha*R);
  const z=Math.acos(Math.max(-1,Math.min(1,cz)))*D; let el=90-z;
  const ref=el>85?0:el>5?58.1/Math.tan(el*R)-0.07/Math.tan(el*R)**3+0.000086/Math.tan(el*R)**5
    :el>-0.575?1735+el*(-518.2+el*(103.4+el*(-12.79+el*0.711))):-20.772/Math.tan(el*R);
  el+=ref/3600;
  let az=Math.acos(Math.max(-1,Math.min(1,((Math.sin(LAT*R)*Math.cos(z*R))-Math.sin(dec*R))/(Math.cos(LAT*R)*Math.sin(z*R)))) )*D;
  az=ha>0?(az+180)%360:(540-az)%360;
  return {el,az};
}
const hm=m=>`${String(Math.floor(m/60)).padStart(2,'0')}:${String(Math.round(m%60)).padStart(2,'0')}`;
function find(target){for(let m=180;m<800;m+=0.1){if(solar(m).el>=target)return m;}return null;}
console.log('Sat 29 Aug 2026 — Middelkerke (51.185N, 2.820E), CEST');
console.log('day of week check:',new Date(Date.UTC(2026,7,29)).toUTCString().slice(0,3));
const SHORE=56, SEAWARD=326;      // coastline bearing / direction out to sea
const SINV=0.245;                 // foreshortening at 100 m viewing distance
console.log('\nevent        time    sun az    shadow az   6cm ridge shadow   along-shore  seaward   APPARENT');
for(const [name,t] of [['sunrise',-0.833],['8 deg',8],['12 deg',12],['20 deg',20],['30 deg',30]]){
  const m=find(t); if(m===null){console.log(name,'n/a');continue;}
  const s=solar(m), shAz=(s.az+180)%360;
  const len=t<=0?Infinity:0.06/Math.tan(s.el*R);
  const rel=((shAz-SHORE)+540)%360-180;               // angle from shoreline axis
  const along=Math.abs(len*Math.cos(rel*R)), sea=Math.abs(len*Math.sin(rel*R));
  const app=Math.hypot(along, sea*SINV);
  const dir=['N','NNE','NE','ENE','E','ESE','SE','SSE','S','SSW','SW','WSW','W','WNW','NW','NNW'][Math.round(shAz/22.5)%16];
  console.log(`${name.padEnd(9)} ${hm(m)}   ${s.az.toFixed(0).padStart(3)}°     ${shAz.toFixed(0).padStart(3)}° ${dir.padStart(3)}    ${isFinite(len)?(len*100).toFixed(0)+' cm':'(grazing)'}`.padEnd(74)
    +`${(along*100).toFixed(0).padStart(4)} cm   ${(sea*100).toFixed(0).padStart(3)} cm   ${(app*100).toFixed(0).padStart(4)} cm`);
}
console.log('\nhourly:  time   elev   sun az   shadow az   6cm shadow');
for(let h=6;h<=11;h++){for(const mm of [0,30]){const m=h*60+mm,s=solar(m);
 if(s.el<0)continue; const shAz=(s.az+180)%360;
 console.log(`        ${hm(m)}  ${s.el.toFixed(1).padStart(5)}°  ${s.az.toFixed(0).padStart(3)}°     ${shAz.toFixed(0).padStart(3)}°      ${(0.06/Math.tan(s.el*R)*100).toFixed(0).padStart(3)} cm`);}}

// ---- how the shadow lands on the letterforms ----
// letters: 3 m deep (326 deg axis) x 1.2 m wide (056 deg axis), stroke 20 cm, ridge 6 cm
const SW=0.20, RID=0.06, LW=1.20, SIN=0.245;
console.log('\nshadow vs letterform (stroke 20cm, ridge 6cm, letter 1.2m wide x 3m deep):');
console.log(' time   elev  shadow  perp-to-STEM  stem looks  perp-to-BAR  bar looks   O counter');
for(let m=7*60+30;m<=10*60+30;m+=15){
  const s=solar(m); if(s.el<3)continue;
  const shAz=(s.az+180)%360, L=RID/Math.tan(s.el*R);
  const relStem=((shAz-SEAWARD)+540)%360-180;   // stem runs seaward
  const relBar=((shAz-SHORE)+540)%360-180;      // bar runs alongshore
  const spStem=Math.abs(L*Math.sin(relStem*R)); // widens stem alongshore (full size)
  const spBar=Math.abs(L*Math.sin(relBar*R));   // widens bar seaward (foreshortened)
  const stemApp=(SW+spStem), barApp=(SW+spBar)*SIN, counter=LW-2*SW-spStem;
  console.log(`${hm(m)}  ${s.el.toFixed(1).padStart(4)}°  ${(L*100).toFixed(0).padStart(4)}cm   ${(spStem*100).toFixed(0).padStart(4)} cm      ${(stemApp*100).toFixed(0).padStart(3)} cm     ${(spBar*100).toFixed(0).padStart(4)} cm     ${(barApp*100).toFixed(1).padStart(4)} cm   ${(counter*100).toFixed(0).padStart(4)} cm ${counter<0.25?'<- closing':counter<0.4?'<- tight':''}`);
}
// civil dawn
for(let m=300;m<430;m+=0.5){if(solar(m).el>=-6){console.log('\ncivil dawn (usable light):',hm(m));break;}}
console.log('sunset for reference:', (()=>{for(let m=1100;m<1350;m+=0.5){if(solar(m).el<=-0.833)return hm(m);}})());

// ---- does the seafront wall of buildings shade the letters? ----
// Middelkerke's dijk is a continuous ~8-storey wall along bearing 056.
const HB=27;   // building crest above hard sand: 3.5 m dike + ~23.5 m building
console.log('\nseafront-wall shadow reach onto the beach (crest 27 m above sand):');
console.log(' time   elev   shadow len   reach OUT from dike   letters at 100 m?');
for(let m=6*60+55;m<=9*60+30;m+=10){
  const s=solar(m); if(s.el<=0.3)continue;
  const shAz=(s.az+180)%360, L=HB/Math.tan(s.el*R);
  const rel=Math.abs(((shAz-SHORE)+540)%360-180);
  const reach=L*Math.sin(rel*R);
  console.log(`${hm(m)}  ${s.el.toFixed(1).padStart(4)}°  ${reach>900?'   >900':(L).toFixed(0).padStart(6)} m   ${reach>900?'  >900':reach.toFixed(0).padStart(6)} m            ${reach<100?'SUNLIT':'IN SHADOW'}`);
}
