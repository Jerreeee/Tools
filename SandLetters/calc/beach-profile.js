#!/usr/bin/env node
/* Where BEACH_FOOT and BEACH_SLOPE in SandLetters.html come from.
 *
 * Walks a transect straight out to sea from the dijk and asks Digitaal
 * Vlaanderen's DHMV-II 1 m lidar terrain model for the height at each step,
 * one WMS GetFeatureInfo per point, then fits a line to the part that is
 * actually beach. Needs a network connection; nothing at runtime uses it.
 *
 *   node calc/beach-profile.js                 # the default transect
 *   node calc/beach-profile.js --along -400    # 400 m down the coast
 *   node calc/beach-profile.js --step 5 --to 400
 *
 * Heights come back in m TAW, which is what the tide tables use, so the two
 * meet without a datum conversion. Re-run it after a beach nourishment —
 * Middelkerke was last filled in spring 2014 and the lidar is from about then,
 * so the absolute height at the dijk is the number most likely to have moved.
 */
"use strict";

var WMS = "https://geo.api.vlaanderen.be/DHMV/wms";
var LAYER = "DHMVII_DTM_1m";
/* on the promenade at Middelkerke, at the top of the seawall */
var LAT0 = 51.1886, LON0 = 2.81610;
var SEAWARD = 326;              /* bearing of the walk out, deg true */
var COAST = 56;                 /* bearing along the shore, to the NE */

var arg = process.argv.slice(2);
function opt(name, dflt) {
  var i = arg.indexOf("--" + name);
  return i < 0 ? dflt : Number(arg[i + 1]);
}
var STEP = opt("step", 15), TO = opt("to", 320), ALONG = opt("along", 0);

var RAD = Math.PI / 180;
function offset(lat, lon, bearing, metres) {
  return [lat + Math.cos(bearing * RAD) * metres / 111320,
          lon + Math.sin(bearing * RAD) * metres / (111320 * Math.cos(lat * RAD))];
}

async function heightAt(lat, lon) {
  var e = 0.00001;
  var url = WMS + "?service=WMS&version=1.3.0&request=GetFeatureInfo"
    + "&layers=" + LAYER + "&query_layers=" + LAYER
    + "&crs=EPSG:4326&bbox=" + [lat - e, lon - e, lat + e, lon + e].map(function (v) { return v.toFixed(7); }).join(",")
    + "&width=3&height=3&i=1&j=1&info_format=text/plain";
  var txt = await (await fetch(url)).text();
  var m = txt.match(/Pixel Value;\s*(-?[\d.]+)/);
  return m ? Number(m[1]) : null;
}

/* least squares over whatever range of the transect the caller believes is the
   beach plane — everything between the foot of the revetment and the water the
   lidar happened to catch */
function fit(pts) {
  var n = pts.length, sx = 0, sy = 0, sxx = 0, sxy = 0;
  pts.forEach(function (p) { sx += p[0]; sy += p[1]; sxx += p[0] * p[0]; sxy += p[0] * p[1]; });
  var slope = (n * sxy - sx * sy) / (n * sxx - sx * sx), icpt = (sy - slope * sx) / n;
  var rms = Math.sqrt(pts.reduce(function (a, p) {
    var e = p[1] - (icpt + slope * p[0]); return a + e * e;
  }, 0) / n);
  return { slope: slope, icpt: icpt, rms: rms };
}

(async function () {
  var start = ALONG ? offset(LAT0, LON0, COAST, ALONG) : [LAT0, LON0];
  console.log("transect from %s, %s  bearing %d°%s",
    start[0].toFixed(5), start[1].toFixed(5), SEAWARD,
    ALONG ? "  (" + ALONG + " m along the shore)" : "");
  console.log("     m      m TAW");

  var pts = [], d, p, z;
  for (d = 0; d <= TO; d += STEP) {
    p = offset(start[0], start[1], SEAWARD, d);
    z = await heightAt(p[0], p[1]);
    if (z === null) { console.log("%s      —", String(d).padStart(6)); continue; }
    console.log("%s   %s", String(d).padStart(6), z.toFixed(2).padStart(6));
    pts.push([d, z]);
  }

  /* The walk starts on the promenade and ends in the sea, so trim both: drop
     anything above the revetment, and the flat tail where every reading is the
     water surface the lidar bounced off rather than sand. */
  var lowest = Math.min.apply(null, pts.map(function (p) { return p[1]; }));
  var beach = pts.filter(function (p) { return p[1] < 4.7 && p[1] > lowest + 0.25; });
  if (beach.length < 4) { console.log("\nnot enough beach in this transect to fit"); return; }

  var f = fit(beach);
  var foot = f.icpt + f.slope * beach[0][0];
  console.log("\nbeach plane over %d–%d m, %d points",
    beach[0][0], beach[beach.length - 1][0], beach.length);
  console.log("  slope     %s%%  (1:%d)", (-f.slope * 100).toFixed(3), Math.round(-1 / f.slope));
  console.log("  rms       %s m", f.rms.toFixed(3));
  console.log("  at the foot of the dijk (%d m out)  %s m TAW", beach[0][0], foot.toFixed(2));
  console.log("\n  -> BEACH_FOOT=%s, BEACH_SLOPE=%s", foot.toFixed(2), (-f.slope).toFixed(4));
  console.log("     water's edge at h m TAW = (BEACH_FOOT - h) / BEACH_SLOPE metres out");

  /* The slope is solid; the height at the foot is not, because there is no sharp
     point where revetment stops and beach starts — blown sand banks up against
     the wall and the trim window slides with it. Different step sizes and
     transects land anywhere in 4.37–4.51 m TAW. Say so rather than trusting the
     last two digits: 10 cm of height is 5 m of waterline. */
  var SHIPPED_FOOT = 4.43, SHIPPED_SLOPE = 0.0204;
  var atMid = function (fo, sl) { return (fo - 2.5) / sl; };
  console.log("\nshipped in SandLetters.html: BEACH_FOOT=%s, BEACH_SLOPE=%s",
    SHIPPED_FOOT.toFixed(2), SHIPPED_SLOPE.toFixed(4));
  console.log("  against this run, the water's edge at mid-tide differs by %d m",
    Math.round(Math.abs(atMid(SHIPPED_FOOT, SHIPPED_SLOPE) - atMid(foot, -f.slope))));
})();
