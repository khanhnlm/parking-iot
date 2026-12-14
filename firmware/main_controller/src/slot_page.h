#pragma once
#include <Arduino.h>
#include "park_coordinates.h"
const char SLOT_PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="vi"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Parking · Kiểm tra vị trí v5</title>
<style>
*{box-sizing:border-box}body{margin:0;background:#eef2f7;color:#172339;font:16px system-ui,sans-serif}
main{max-width:820px;margin:auto;padding:18px 16px 110px}h1{font-size:25px;margin:6px 0}h2{font-size:19px;margin:0 0 12px}
p{line-height:1.5}small,.muted{color:#52647c}section{background:white;padding:18px;border-radius:14px;margin:16px 0;border:1px solid #d6dfeb}
button,select{font:inherit;padding:12px;border-radius:9px;border:1px solid #b4c3d7;background:#fff;color:#162e4f;cursor:pointer}
button:disabled,select:disabled{opacity:.45;cursor:not-allowed}button.primary{background:#1458c8;color:white;border:0}
.row{display:flex;gap:10px;flex-wrap:wrap;align-items:center}.row>*{flex:1}.slots{display:grid;grid-template-columns:repeat(4,1fr);gap:10px;margin:10px 0}
.slot{padding:15px 6px}.slot.selected{background:#dbeafe;border:2px solid #1458c8}
#message{white-space:pre-wrap;padding:12px;border-radius:8px;background:#e8f0ff;min-height:48px}
#connection.bad,#message.bad{background:#fee2e2;color:#8c1717}#connection{padding:8px 12px;border-radius:8px;background:#e4f4ec;margin-top:12px}
#confirmBox{background:#fff4cf;border:1px solid #dbb03a;padding:14px;border-radius:9px;margin-top:14px}
[hidden]{display:none!important}.stats{display:flex;gap:20px;flex-wrap:wrap;margin:12px 0}.stats b{display:block;font-size:22px}
footer{position:fixed;bottom:0;left:0;right:0;background:#fff;padding:10px 16px;border-top:1px solid #ccd5e2;z-index:10}
footer>div{max-width:788px;margin:auto;display:flex;gap:10px}#stop{background:#bc2027;color:white;border:0;font-weight:800;flex:2}#resume{flex:1}
a{color:#1458c8}
</style></head><body><main>
<small>KHỐI NÂNG HẠ · WEB V5 · TỌA ĐỘ CỐ ĐỊNH</small><h1>Kiểm tra vị trí ô đỗ</h1>
<p><strong>Có khóa chống kẹt</strong>: chỉ xoay khi pallet đã thu; chỉ lên/xuống khi pallet đã thu và bàn xoay ở hướng 0 (trừ nâng/hạ trong khoảng THẤP–CAO của ô đang đứng).</p>
<div id="connection">Đang kết nối ESP32…</div>
<div class="stats"><div>Nâng từ gốc<b id="lift">—</b></div><div>Góc xoay<b id="rot">—</b></div><div>Pallet<b id="pallet">—</b></div></div>
<div id="message" role="status" aria-live="polite">Đang đọc trạng thái…</div>
<section><h2>1. Căn gốc ô 0.0</h2>
<p>Căn tay bàn xoay về hướng ô số 0 khi động cơ đã dừng, rồi bấm nút dưới. Nếu sau này xoay tay, cần báo lại hướng 0.</p>
<button id="rotateOrigin">Đã căn tay hướng 0</button>
<p id="originStatus" class="muted">Chưa đọc được mốc.</p>
<p>Lên/Xuống chỉ chạy khi pallet đã thu và bàn xoay ở hướng 0. Khi đã căn đúng vị trí THẤP của ô 0.0, bấm lưu gốc nâng.</p>
<div class="row"><select id="jogSize" aria-label="Khoảng chỉnh mỗi lần"><option value="40">0,1 mm</option><option value="200">0,5 mm</option><option value="400" selected>1 mm</option><option value="2000">5 mm</option><option value="4000">10 mm</option></select>
<button id="down">↓ Xuống</button><button id="up">↑ Lên</button></div>
<p><button id="liftOrigin" class="primary">Lưu vị trí này làm gốc nâng 0.0</button></p>
<div id="confirmBox" hidden><p id="confirmText"></p><div class="row"><button id="confirmOrigin" class="primary">Xác nhận tại vị trí này</button><button id="cancelOrigin">Hủy</button></div></div>
</section>
<section><h2>2. Bấm ô để đi tới vị trí THẤP</h2>
<p class="muted">Tầng 0: 0 / 15 mm · Tầng 1: 80 / 95 mm · Tầng 2: 160 / 175 mm.<br>Hướng 0 / 1 / 2 / 3: 0° / 90° / 180° / −90°.</p>
<div id="slots"></div>
<p id="selected">Ô chọn: 0.0</p><div class="row"><button id="low">Tới THẤP</button><button id="high">Tới CAO (+15 mm)</button></div>
<div class="row" style="margin-top:10px"><button id="pick">Test NHẶT tại ô chọn</button><button id="drop">Test THẢ tại ô chọn</button></div>
<p class="muted">NHẶT: tới THẤP → đưa pallet ra → nâng lên CAO → thu vào. THẢ: tới CAO → đưa ra → hạ xuống THẤP → thu vào. Thời gian trượt: đẩy )HTML" PARK_STR(PARK_EXTEND_S) R"HTML( giây, thu )HTML" PARK_STR(PARK_RETRACT_S) R"HTML( giây; cộng thêm thời gian nâng/hạ.</p>
<p class="muted">Cần nâng/hạ khác khoảng của ô: xoay về hướng 0 → nâng/hạ → xoay tới ô. Cùng độ cao: xoay thẳng tới ô.<br>Từ hướng 2 sang 3 quay ngược 270°. Cần đủ 2 mốc gốc mới chạy được.</p>
</section>
<section><h2>3. Đưa pallet ra / vào</h2><div class="row"><button id="extend">Đưa ra · )HTML" PARK_STR(PARK_EXTEND_S) R"HTML( giây</button><button id="retract">Thu vào · )HTML" PARK_STR(PARK_RETRACT_S) R"HTML( giây</button></div>
<div class="row" style="margin-top:10px"><button id="markIn">Đã thu pallet</button></div>
<p class="muted">Hai nút "Đã…" chỉ sửa trạng thái ghi nhớ cho khớp thực tế, không gửi lệnh tới pallet.</p>
<p class="muted">Chạy full tốc độ. Mỗi lần bấm đẩy chạy đủ )HTML" PARK_STR(PARK_EXTEND_S) R"HTML( giây, thu chạy đủ )HTML" PARK_STR(PARK_RETRACT_S) R"HTML( giây, kể cả khi trạng thái đang báo đã ra/đã thu.</p></section>
<p class="row"><a href="/wifi">Cấu hình Wi-Fi / backend</a> · <a href="/update">Nạp firmware (OTA)</a><button id="exit">Thoát về chạy thường</button></p>
</main><footer><div><button id="stop">DỪNG KHẨN CẤP</button><button id="resume" disabled>Bỏ khóa dừng</button></div></footer>
<script>
const $=id=>document.getElementById(id);
let S=null, online=false, pending=false, revision=0, selected=[0,0], origin=null, restarting=false;
function tell(text,bad=false){$('message').textContent=text;$('message').classList.toggle('bad',bad);}
async function request(path,data){
  const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),6000);
  try{
    const opts={cache:'no-store',signal:controller.signal};
    if(data!==undefined){opts.method='POST';opts.headers={'Content-Type':'application/x-www-form-urlencoded'};opts.body=new URLSearchParams({profile:5,...data});}
    const r=await fetch(path,opts);
    if(!r.ok)throw new Error(await r.text());
    return path==='/api/state'?await r.json():await r.text();
  }finally{clearTimeout(timer);}
}
function render(){
  const locked=!online||pending||!S||S.busy||S.stopped||restarting;
  $('connection').textContent=online?(S.busy?'ESP32 đang chạy…':S.stopped?'Đã khóa dừng':'Đã kết nối ESP32'):'Mất kết nối — chưa xác nhận trạng thái cơ cấu';
  $('connection').classList.toggle('bad',!online||!!S?.stopped);
  if(S){
    $('lift').textContent=(S.lift/400).toFixed(1)+' mm';$('rot').textContent=(S.rot*360/3200).toFixed(1)+'°';
    $('pallet').textContent=S.ext?'Ở ngoài / chưa thu xong':'Đã thu';
    $('originStatus').textContent='Hướng 0: '+(S.rotateReady?'đã nhận':'chưa căn')+' · Gốc nâng: '+(S.liftReady?'đã lưu':'chưa lưu');
  }
  const alignment=locked||!!origin;
  $('rotateOrigin').disabled=alignment;
  for(const id of ['jogSize','liftOrigin'])$(id).disabled=alignment;
  // Dang chinh len/xuong thi van bam them duoc: board cong don vao lan chinh dang chay.
  const jogLock=!online||pending||!S||S.stopped||restarting||!!origin||(S.busy&&!S.jogging);
  $('up').disabled=jogLock;$('down').disabled=jogLock;
  const markLock=!online||pending||!S||S.busy||restarting;
  $('markIn').disabled=markLock;
  const move=alignment;
  for(const b of document.querySelectorAll('.slot')){b.disabled=move;b.classList.toggle('selected',b.dataset.slot===selected.join('.'));}
  $('low').disabled=move;
  $('high').disabled=move;
  $('pick').disabled=move;
  $('drop').disabled=move;
  $('extend').disabled=move;
  $('retract').disabled=alignment;
  $('resume').disabled=!online||pending||!!S?.busy||!S?.stopped;
  $('exit').disabled=move;
  $('confirmOrigin').disabled=locked||!origin;
  $('cancelOrigin').disabled=pending;
  $('confirmBox').hidden=!origin;
  $('selected').textContent='Ô chọn: '+selected.join('.');
  const selectedSlot=S?.slots.find(s=>s.f===selected[0]&&s.a===selected[1]);
  $('high').textContent=selectedSlot?'Tới CAO (+'+((selectedSlot.high-selectedSlot.low)/400)+' mm)':'Tới CAO';
  // STOP deliberately never disabled.
}
async function refresh(token=revision){
  const state=await request('/api/state');
  if(token!==revision)return false;
  if(state.profile!==5||!Array.isArray(state.slots)||state.slots.length!==9)throw new Error('Không đúng firmware web v5. Hãy nạp bản mới.');
  S=state;online=true;render();return true;
}
async function action(work){
  if(pending||restarting)return;
  pending=true;const token=++revision;render();
  try{
    if(!await refresh(token)||token!==revision)return;
    await work(token);
  }catch(e){tell('Chưa hoàn tất: '+e.message+' Không tự gửi lại lệnh.',true);}
  finally{pending=false;render();}
}
async function move(op,extra={}){
  if(origin)return;
  return action(async token=>{
    if(S.stopped||(S.busy&&!(op==='jog'&&S.jogging)))throw new Error('Chờ dừng hoặc bỏ khóa trước.');
    const msg=await request('/api/job',{op,...extra});
    if(token!==revision)return;
    tell(msg);await refresh(token);
  });
}
async function go(f,a,high=false){
  selected=[f,a];render();
  return move('goto',{f,a,tohigh:high?1:0});
}
async function stageOrigin(axes){
  return action(async()=>{
    if(S.busy||S.stopped)throw new Error('Cần dừng hẳn và bỏ khóa dừng.');
    origin={axes,lift:S.lift,rot:S.rot};
    $('confirmText').textContent=axes==='rotate'?'Xác nhận bạn đã căn TAY bàn xoay đúng hướng ô 0. Nút này chỉ nhận mốc, không quay động cơ.':'Xác nhận độ cao hiện tại là vị trí THẤP ô 0.0. Các tầng khác sẽ cách gốc 80 và 160 mm.';
    render();
  });
}
async function applyOrigin(){
  if(!origin)return;
  const expected={...origin};
  return action(async token=>{
    if(S.lift!==expected.lift||S.rot!==expected.rot)throw new Error('Vị trí đã đổi. Hủy và chọn mốc lại.');
    const msg=await request('/api/origin',{...expected,confirm:1});
    if(token!==revision)return;
    origin=null;await refresh(token);tell(msg);
  });
}
async function stop(){
  ++revision;origin=null;render();tell('Đang gửi yêu cầu dừng…');
  try{tell(await request('/api/stop',{}));await refresh();}
  catch(e){online=false;tell('CHƯA XÁC NHẬN DỪNG: '+e.message+'. Nếu cơ cấu còn chạy, dùng ngắt nguồn động cơ.',true);}
  render();
}
for(let f=2;f>=0;f--){
  const label=document.createElement('p');label.textContent='Tầng '+f;$('slots').appendChild(label);
  const row=document.createElement('div');row.className='slots';$('slots').appendChild(row);
  for(let a=0;a<(f===0?1:4);a++){
    const b=document.createElement('button');b.className='slot';b.dataset.slot=f+'.'+a;b.textContent='Ô '+f+'.'+a;
    b.onclick=()=>go(f,a);row.appendChild(b);
  }
}
// Xac nhan bang cach bam 2 lan: trinh duyet cua trang cau hinh WiFi (captive
// portal) tren dien thoai thuong chan hop thoai confirm() nen nut khong chay.
function twoTap(btn,fn){
  if(btn.dataset.armed){clearTimeout(+btn.dataset.armed);delete btn.dataset.armed;btn.textContent=btn.dataset.label;return fn();}
  btn.dataset.label=btn.textContent;btn.textContent='Bấm lần nữa để xác nhận';
  btn.dataset.armed=setTimeout(()=>{delete btn.dataset.armed;btn.textContent=btn.dataset.label;},4000);
}
$('pick').onclick=()=>twoTap($('pick'),()=>move('pick',{f:selected[0],a:selected[1]}));
$('drop').onclick=()=>twoTap($('drop'),()=>move('drop',{f:selected[0],a:selected[1]}));
$('low').onclick=()=>go(...selected);$('high').onclick=()=>go(...selected,true);
$('up').onclick=()=>move('jog',{steps:Number($('jogSize').value)});
$('down').onclick=()=>move('jog',{steps:-Number($('jogSize').value)});
$('extend').onclick=()=>move('pext');
async function mark(ext){
  return action(async token=>{tell(await request('/api/pmark',{ext:ext?1:0}));await refresh(token);});
}
$('markIn').onclick=()=>twoTap($('markIn'),()=>mark(false));$('retract').onclick=()=>move('pret');
$('rotateOrigin').onclick=()=>stageOrigin('rotate');$('liftOrigin').onclick=()=>stageOrigin('lift');
$('confirmOrigin').onclick=applyOrigin;$('cancelOrigin').onclick=()=>{origin=null;render();};
$('stop').onclick=stop;
$('resume').onclick=()=>action(async token=>{tell(await request('/api/resume',{}));await refresh(token);});
$('exit').onclick=()=>action(async()=>{tell(await request('/api/exit',{}));restarting=true;});
async function poll(){
  if(!pending&&!restarting){
    const token=revision;
    try{if(await refresh(token))tell(S.msg);}
    catch(e){if(token===revision){online=false;tell('Không đọc được ESP32: '+e.message,true);render();}}
  }
  setTimeout(poll,1000);
}
render();poll();
</script></body></html>
)HTML";
