// Stroke length of monoline capitals, letter height H=1, width W=r
function ellipse(a,b){ // Ramanujan perimeter, semi-axes a,b
  return Math.PI*(3*(a+b)-Math.sqrt((3*a+b)*(a+3*b)));
}
const L={
  T:r=>1+r,                                  // stem + top bar
  O:r=>ellipse(r/2,0.5),                     // oval outline
  N:r=>2+Math.hypot(r,1),                    // 2 stems + diagonal
  E:r=>1+2*r+0.85*r,                         // stem + top/bottom bars + shorter middle
  Lx:r=>1+r,                                 // stem + foot
  K:r=>1+2*Math.hypot(r,0.5),                // stem + 2 arms from mid-height
};
const word={TOON:r=>L.T(r)+2*L.O(r)+L.N(r), ELKE:r=>2*L.E(r)+L.Lx(r)+L.K(r)};
const strokes={TOON:2+1+1+3, ELKE:4+2+3+4};
console.log('r=W/H   TOON    ELKE    diff    winner');
for(const r of [0.55,0.6,0.65,0.7,0.75,0.8,0.9,1.0]){
  const t=word.TOON(r), e=word.ELKE(r), d=(e-t)/t*100;
  console.log(`${r.toFixed(2)}   ${t.toFixed(3)}  ${e.toFixed(3)}  ${(d>=0?'+':'')+d.toFixed(1)}%  ${d>0?'TOON easier':'ELKE easier'}`);
}
console.log('\nseparate strokes: TOON',strokes.TOON,' ELKE',strokes.ELKE);
// per-letter at r=0.7
const r=0.7;
console.log('\nper letter @ r=0.70 (units of letter height):');
for(const [k,f] of Object.entries({T:L.T,O:L.O,N:L.N,E:L.E,L:L.Lx,K:L.K})) console.log(' ',k,f(r).toFixed(3));
// real-world: H=1.5 m letters, trench 15cm wide x 8cm deep
const H=1.5, area=0.15*0.08;
for(const w of ['TOON','ELKE']){
  const len=word[w](0.7)*H;
  console.log(`\n${w}: ${len.toFixed(2)} m of line -> ${(len*area*1000).toFixed(0)} litres of sand (~${(len*area*1600).toFixed(0)} kg)`);
}
