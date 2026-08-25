const DEG=180/Math.PI;
// eye height above hard sand: dike 3.5m + 7 floors * 2.9m + eye 1.5m
const EYE=3.5+7*2.9+1.5;
console.log('eye height above hard sand ~',EYE.toFixed(1),'m\n');
console.log('dist   slantR   depression  squash(sin)  1m depth looks like');
for(const d of [100,125,150]){
  const th=Math.atan(EYE/d), R=Math.hypot(d,EYE);
  console.log(`${d}m   ${R.toFixed(0)}m    ${(th*DEG).toFixed(1)}°        ${Math.sin(th).toFixed(3)}        ${(Math.sin(th)*100).toFixed(0)} cm tall`);
}
function ellipse(a,b){return Math.PI*(3*(a+b)-Math.sqrt((3*a+b)*(a+3*b)));}
const Lt={T:r=>1+r,O:r=>ellipse(r/2,0.5),N:r=>2+Math.hypot(r,1),
 E:r=>1+2.85*r,L:r=>1+r,K:r=>1+2*Math.hypot(r,0.5)};
const words={TOON:r=>Lt.T(r)+2*Lt.O(r)+Lt.N(r), ELKE:r=>2*Lt.E(r)+Lt.L(r)+Lt.K(r)};
function design(H,W,d,label){
  const th=Math.atan(EYE/d),R=Math.hypot(d,EYE),s=Math.sin(th),r=W/H;
  const Ha=H*s, Wa=W;
  const angH=Ha/R*(180/Math.PI)*60, angW=Wa/R*(180/Math.PI)*60;
  const len=(words.TOON(r)+words.ELKE(r))*H;
  const vol=len*0.20*0.07;
  console.log(`${label.padEnd(12)} H=${H}m W=${W}m @${d}m | looks ${(Ha*100).toFixed(0)}x${(Wa*100).toFixed(0)}cm  ${angH.toFixed(0)}'x${angW.toFixed(0)}' | shape ${(Wa/Ha).toFixed(2)}:1 wide | trench ${len.toFixed(0)}m  ${vol.toFixed(2)}m3 ~${(vol*1600).toFixed(0)}kg  ~${(len/1.5).toFixed(0)}min`);
}
console.log('\n(both names, 20cm x 7cm trench, 1.5 m/min per digger-pair)\n');
design(2,1.0,100,'minimal');
design(3,1.2,100,'RECOMMENDED');
design(4,1.4,100,'generous');
design(3,1.2,150,'rec @150m');
design(4,1.2,150,'fix for 150m');
console.log('\nletter footprint (4 letters + 40% gaps), H=3 W=1.2:');
console.log('  each name',(4*1.2+3*0.48).toFixed(1),'m wide,',3,'m deep');
console.log('  both side by side ~',(2*(4*1.2+3*0.48)+3).toFixed(1),'m of shoreline');
// shadow check
for(const sunEl of [8,12,20]) console.log(`  sun ${sunEl}° -> 6cm ridge casts ${(6/Math.tan(sunEl*Math.PI/180)).toFixed(0)}cm shadow`);
