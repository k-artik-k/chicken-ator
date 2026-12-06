import os, json, base64
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRATCH = r"C:\Users\pkart\.gemini\antigravity\brain\5b0bc5c3-440e-4d3c-bedd-fd8069d83c46\scratch"
BUNDLE = os.path.join(SCRATCH, "extracted", "web_bundle.json")
OUT_ICO = os.path.join(ROOT, "src", "chicken.ico")

d = json.load(open(BUNDLE, "r", encoding="utf-8"))
sh3 = json.dumps(d["shapes"]["3"])

html = f"""<!DOCTYPE html><html><body style="margin:0;background:transparent;">
<canvas id="c" width="256" height="256"></canvas>
<script>
const sh = {sh3};
const cv = document.getElementById("c");
const ctx = cv.getContext("2d");
// Rounded arcade badge background
ctx.fillStyle = "#111116";
ctx.beginPath(); ctx.roundRect(8, 8, 240, 240, 44); ctx.fill();
ctx.lineWidth = 10; ctx.strokeStyle = "#dd2222"; ctx.stroke();
// Draw Bob the Chicken (Shape 3 bounds roughly [-80..80, -80..80])
const b = sh.b;
const w = b[1]-b[0], h = b[3]-b[2];
const sc = 190 / Math.max(w, h);
ctx.translate(128 - ((b[0]+b[1])/2)*sc, 128 - ((b[2]+b[3])/2)*sc);
ctx.scale(sc, sc);
function trace(paths){{
  ctx.beginPath();
  for(const p of paths){{
    ctx.moveTo(p.x, p.y);
    for(const s of p.s) s.length===2 ? ctx.lineTo(s[0],s[1]) : ctx.quadraticCurveTo(s[0],s[1],s[2],s[3]);
  }}
}}
for(const g of sh.g){{
  for(const f of g.f){{
    trace(f.p);
    if(f.st.t==="solid"){{
      const c=f.st.c; ctx.fillStyle=`rgba(${{c[0]}},${{c[1]}},${{c[2]}},${{c[3]/255}})`;
      ctx.fill("evenodd");
    }}
  }}
  for(const l of g.l){{
    trace(l.p); ctx.lineWidth=Math.max(1,l.st.w); ctx.lineCap="round"; ctx.lineJoin="round";
    const c=l.st.c; ctx.strokeStyle=`rgba(${{c[0]}},${{c[1]}},${{c[2]}},${{c[3]/255}})`;
    ctx.stroke();
  }}
}}
</script></body></html>"""
html_path = os.path.join(SCRATCH, "icon_render.html")
open(html_path, "w").write(html)
print("Wrote", html_path)
