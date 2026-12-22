// ps5-retro-trophies - Embedded single-page Web Dashboard UI.
// Copyright (C) 2026 natko
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace web_ui
{

inline constexpr const char kIndexHtml[] = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PS5 Retro Trophies</title>
<style>
:root{--bg:#090d16;--panel:#111827;--panel2:#182235;--border:#24314a;--text:#eef2f7;--muted:#94a3b8;--accent:#2563eb;--accent2:#38bdf8;--ok:#22c55e;--warn:#f59e0b;--danger:#ef4444;--plat:#93c5fd;--gold:#fbbf24;--silver:#cbd5e1;--bronze:#d97706}
*{box-sizing:border-box}
body{margin:0;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;background:radial-gradient(circle at top,#142038 0%,var(--bg) 55%);color:var(--text);min-height:100vh}
header{position:sticky;top:0;z-index:20;background:rgba(9,13,22,.9);backdrop-filter:blur(12px);border-bottom:1px solid var(--border);padding:14px 20px;display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:12px}
.brand{display:flex;align-items:center;gap:10px;font-weight:700;font-size:18px;letter-spacing:.2px}
.brand span{font-size:12px;font-weight:500;color:var(--accent2);background:rgba(56,189,248,.12);padding:2px 8px;border-radius:999px;border:1px solid rgba(56,189,248,.25)}
nav{display:flex;gap:6px;flex-wrap:wrap}
nav button{background:transparent;color:var(--muted);border:1px solid transparent;padding:8px 14px;border-radius:10px;cursor:pointer;font-size:14px;font-weight:600;transition:.15s}
nav button:hover{color:var(--text);background:rgba(255,255,255,.04)}
nav button.active{color:#fff;background:var(--accent);border-color:rgba(255,255,255,.12)}
main{max-width:1120px;margin:22px auto;padding:0 18px 60px}
.tab{display:none}.tab.active{display:block}
.toolbar{display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:10px;margin-bottom:16px}
.btn{background:var(--panel2);color:var(--text);border:1px solid var(--border);padding:8px 14px;border-radius:10px;cursor:pointer;font-size:13px;font-weight:600;transition:.15s;display:inline-flex;align-items:center;gap:6px}
.btn:hover{border-color:#3b4d6e;background:#1e2b42}
.btn:disabled{opacity:.5;cursor:not-allowed}
.btn-primary{background:var(--accent);border-color:#3b82f6;color:#fff}.btn-primary:hover{background:#1d4ed8}
.btn-danger{background:rgba(239,68,68,.15);border-color:rgba(239,68,68,.4);color:#fca5a5}.btn-danger:hover{background:rgba(239,68,68,.28)}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(320px,1fr));gap:14px}
.card{background:var(--panel);border:1px solid var(--border);border-radius:14px;padding:15px;display:flex;flex-direction:column;gap:12px}
.card-head{display:flex;gap:12px;align-items:center}
.card-icon{width:64px;height:64px;border-radius:12px;object-fit:cover;background:#0b1120;border:1px solid var(--border);flex-shrink:0}
.card-title{font-weight:700;font-size:15px;line-height:1.25}
.meta{font-size:12px;color:var(--muted);display:flex;flex-wrap:wrap;gap:6px;margin-top:4px}
.pill{background:var(--panel2);border:1px solid var(--border);padding:2px 7px;border-radius:6px;font-family:ui-monospace,monospace;font-size:11px;color:#cbd5e1}
.bar-wrap{display:flex;align-items:center;gap:10px}
.bar{flex:1;height:8px;background:#0b1120;border-radius:999px;overflow:hidden;border:1px solid var(--border)}
.bar>div{height:100%;background:linear-gradient(90deg,var(--accent),var(--accent2));transition:width .3s}
.grades{display:flex;gap:10px;font-size:12px;color:var(--muted)}
.g-p{color:var(--plat)}.g-g{color:var(--gold)}.g-s{color:var(--silver)}.g-b{color:var(--bronze)}
.actions{display:flex;gap:8px;flex-wrap:wrap}
.panel{background:var(--panel);border:1px solid var(--border);border-radius:14px;padding:18px;margin-bottom:16px}
.panel h2{margin:0 0 12px;font-size:16px}
label{display:block;font-size:13px;color:var(--muted);margin:10px 0 5px}
input[type=text],input[type=password],input[type=number],select{width:100%;background:#0b1120;color:var(--text);border:1px solid var(--border);border-radius:10px;padding:9px 12px;font-size:14px;outline:none}
input:focus,select:focus{border-color:var(--accent2)}
.row{display:grid;grid-template-columns:1fr 1fr;gap:14px}
@media(max-width:700px){.row{grid-template-columns:1fr}}
.check{display:flex;align-items:center;gap:10px;margin:10px 0;cursor:pointer;color:var(--text);font-size:14px}
.check input{width:17px;height:17px;accent-color:var(--accent)}
.results{margin-top:10px;max-height:260px;overflow:auto;border:1px solid var(--border);border-radius:10px;background:#0b1120}
.res-item{padding:9px 12px;border-bottom:1px solid rgba(36,49,74,.6);display:flex;justify-content:space-between;align-items:center;gap:10px;cursor:pointer;font-size:13px}
.res-item:last-child{border-bottom:none}
.res-item:hover{background:rgba(37,99,235,.16)}
.res-item.selected{background:rgba(37,99,235,.3)}
.logbox{background:#060910;border:1px solid var(--border);border-radius:10px;padding:12px;font-family:ui-monospace,monospace;font-size:12px;color:#cbd5e1;white-space:pre-wrap;max-height:360px;overflow:auto}
.toast{position:fixed;bottom:18px;right:18px;background:#111c33;border:1px solid var(--accent2);color:#fff;padding:11px 16px;border-radius:12px;font-size:13px;box-shadow:0 10px 30px rgba(0,0,0,.45);display:none;z-index:50;max-width:420px}
.toast.err{border-color:var(--danger);background:#2a1218}
.modal-bg{position:fixed;inset:0;background:rgba(0,0,0,.72);display:none;align-items:center;justify-content:center;padding:18px;z-index:40}
.modal{background:var(--panel);border:1px solid var(--border);border-radius:16px;width:100%;max-width:760px;max-height:86vh;display:flex;flex-direction:column;overflow:hidden}
.modal-head{padding:15px 18px;border-bottom:1px solid var(--border);display:flex;justify-content:space-between;align-items:center;gap:10px}
.modal-body{padding:14px 18px;overflow:auto;display:flex;flex-direction:column;gap:10px}
.tr-row{display:flex;gap:12px;align-items:center;padding:10px;border-radius:12px;background:#0d1424;border:1px solid var(--border)}
.tr-row.locked{opacity:.65}
.tr-icon{width:48px;height:48px;border-radius:10px;object-fit:cover;flex-shrink:0;background:#060910}
.tr-info{flex:1;min-width:0}
.tr-name{font-weight:600;font-size:14px}
.tr-desc{font-size:12px;color:var(--muted);margin-top:2px}
.empty{text-align:center;color:var(--muted);padding:38px 16px;border:1px dashed var(--border);border-radius:14px}
.hint{font-size:12px;color:var(--muted);margin-top:4px}
</style>
</head>
<body>
<header>
  <div class="brand">PS5 Retro Trophies <span id="statusPill">Loading...</span></div>
  <nav>
    <button class="active" data-tab="sets">Trophy Sets</button>
    <button data-tab="create">Create</button>
    <button data-tab="backup">Backup &amp; Restore</button>
    <button data-tab="settings">Settings &amp; Logs</button>
  </nav>
</header>

<main>
  <section id="tab-sets" class="tab active">
    <div class="toolbar">
      <div style="font-size:14px;color:var(--muted)" id="setsSummary">Loading installed retro trophy sets...</div>
      <div style="display:flex;gap:8px">
        <button class="btn" onclick="loadSets()">Refresh</button>
        <button class="btn btn-primary" id="btnSyncAll" onclick="syncAll()">Sync All</button>
      </div>
    </div>
    <div id="setsGrid" class="grid"></div>
  </section>

  <section id="tab-create" class="tab">
    <div class="panel">
      <h2>Create Native PS5 Trophy Set</h2>
      <div class="row">
        <div>
          <label>Tile</label>
          <select id="fwdSelect" onchange="onFwdChange()"></select>
          <div class="hint" id="fwdHint"></div>
        </div>
        <div>
          <label>Title ID (9 chars, e.g. PPSA99320)</label>
          <input type="text" id="createTid" maxlength="9" placeholder="PPSA99320">
        </div>
      </div>
      <div class="row" style="margin-top:6px">
        <div>
          <label>RetroAchievements Console (for title search)</label>
          <select id="consoleSelect">
            <option value="21">PlayStation 2 (21)</option>
            <option value="12">PlayStation (12)</option>
            <option value="16">GameCube (16)</option>
            <option value="40">Dreamcast (40)</option>
            <option value="3">SNES (3)</option>
            <option value="7">NES (7)</option>
            <option value="2">Nintendo 64 (2)</option>
            <option value="5">Game Boy Advance (5)</option>
            <option value="4">Game Boy (4)</option>
            <option value="6">Game Boy Color (6)</option>
            <option value="18">Nintendo DS (18)</option>
            <option value="1">Mega Drive / Genesis (1)</option>
            <option value="41">PSP (41)</option>
            <option value="27">Arcade (27)</option>
            <option value="8">PC Engine (8)</option>
            <option value="25">Atari 2600 (25)</option>
          </select>
        </div>
        <div>
          <label>Search RetroAchievements by Title</label>
          <div style="display:flex;gap:8px">
            <input type="text" id="searchQuery" placeholder="e.g. Spyro the Dragon" onkeydown="if(event.key==='Enter')searchRA()">
            <button class="btn" id="btnSearch" onclick="searchRA()">Search</button>
          </div>
        </div>
      </div>
      <div id="searchResults" class="results" style="display:none"></div>
      <div class="row" style="margin-top:10px">
        <div>
          <label>RetroAchievements Game ID</label>
          <input type="number" id="createRaId" placeholder="e.g. 11279">
        </div>
        <div>
          <label>Display Title Override (optional)</label>
          <input type="text" id="createTitle" placeholder="Leave blank to use RA game title">
        </div>
      </div>
      <div style="margin-top:16px;display:flex;gap:10px;align-items:center">
        <button class="btn btn-primary" id="btnCreate" onclick="createSet()">Create Trophy Set</button>
        <span class="hint" id="createStatus"></span>
      </div>
    </div>
  </section>

  <section id="tab-backup" class="tab">
    <div class="panel">
      <h2>Backup &amp; Restore Retro Trophy Sets</h2>
      <p style="color:var(--muted);font-size:14px;margin-top:0">
        Backs up only synthetic retro trophy sets (<code>NPWR8xxxx_00</code>) and <code>trophies.json</code> to
        <code>/data/ps5-retro-trophies/backups/</code>. Retail PS5 trophies are never touched.
      </p>
      <div style="display:flex;gap:10px;flex-wrap:wrap">
        <button class="btn btn-primary" id="btnBackup" onclick="doBackup()">Backup All Retro Trophies</button>
        <button class="btn btn-danger" id="btnRestore" onclick="doRestore()">Restore from Backup</button>
      </div>
    </div>
  </section>

  <section id="tab-settings" class="tab">
    <div class="panel">
      <h2>Settings (<code>/data/ps5-retro-trophies/settings.ini</code>)</h2>
      <div class="row">
        <div>
          <label>RetroAchievements Username</label>
          <input type="text" id="setUser" placeholder="Leave blank to auto-detect from emulator">
          <div class="hint" id="detHint"></div>
        </div>
        <div>
          <label>RetroAchievements Web API Key</label>
          <input type="password" id="setKey" placeholder="Optional (needed for title search)">
        </div>
      </div>
      <div class="row" style="margin-top:6px">
        <div>
          <label>Web Dashboard Port (0 = disable)</label>
          <input type="number" id="setPort" min="0" max="65535">
        </div>
        <div>
          <label>Tiles Root Folder</label>
          <input type="text" id="setRoot" placeholder="/data/homebrew">
        </div>
      </div>
      <div style="margin-top:10px">
        <label class="check"><input type="checkbox" id="setSyncExit"> Automatically sync unlocks when exiting a game tile</label>
        <label class="check"><input type="checkbox" id="setPopups"> Native PS5 trophy popups &amp; chime</label>
        <label class="check"><input type="checkbox" id="setHardcore"> Hardcore unlocks only</label>
        <label class="check"><input type="checkbox" id="setToast"> Show startup notification toast</label>
      </div>
      <div style="margin-top:14px">
        <button class="btn btn-primary" id="btnSave" onclick="saveSettings()">Save Settings</button>
      </div>
    </div>
    <div class="panel">
      <div class="toolbar" style="margin-bottom:8px">
        <h2 style="margin:0">Payload Log</h2>
        <button class="btn" onclick="loadLogs()">Refresh Log</button>
      </div>
      <div id="logBox" class="logbox">Loading...</div>
    </div>
  </section>
</main>

<div id="modalBg" class="modal-bg" onclick="if(event.target===this)closeModal()">
  <div class="modal">
    <div class="modal-head">
      <div>
        <div id="modalTitle" style="font-weight:700;font-size:16px"></div>
        <div id="modalSub" class="hint"></div>
      </div>
      <button class="btn" onclick="closeModal()">Close</button>
    </div>
    <div id="modalBody" class="modal-body"></div>
  </div>
</div>

<div id="toast" class="toast"></div>

<script>
let forwarders=[];
document.querySelectorAll('nav button').forEach(b=>b.onclick=()=>{
  document.querySelectorAll('nav button').forEach(x=>x.classList.remove('active'));
  document.querySelectorAll('.tab').forEach(x=>x.classList.remove('active'));
  b.classList.add('active');
  document.getElementById('tab-'+b.dataset.tab).classList.add('active');
  if(b.dataset.tab==='create'&&!forwarders.length)loadForwarders();
  if(b.dataset.tab==='settings'){loadSettings();loadLogs();}
});

function toast(msg,err=false){
  const t=document.getElementById('toast');
  t.textContent=msg;t.className='toast'+(err?' err':'');t.style.display='block';
  clearTimeout(t._tm);t._tm=setTimeout(()=>t.style.display='none',4200);
}
function esc(s){return String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]))}
async function api(path,opt){
  const r=await fetch(path,opt);
  const d=await r.json().catch(()=>({ok:false,error:'Invalid JSON response'}));
  if(!r.ok||d.ok===false)throw new Error(d.error||('HTTP '+r.status));
  return d;
}

async function loadStatus(){
  try{
    const s=await api('/api/status');
    document.getElementById('statusPill').textContent='Port '+s.port+' · User '+(s.user_hex||'?');
  }catch(e){document.getElementById('statusPill').textContent='Offline';}
}

async function loadSets(){
  const grid=document.getElementById('setsGrid');
  try{
    const d=await api('/api/sets');
    const sets=d.sets||[];
    document.getElementById('setsSummary').textContent=sets.length+' retro trophy set(s) installed';
    if(!sets.length){
      grid.innerHTML='<div class="empty" style="grid-column:1/-1">No retro trophy sets installed yet. Open the <b>Create</b> tab to add one!</div>';
      return;
    }
    grid.innerHTML=sets.map(s=>`
      <div class="card">
        <div class="card-head">
          <img class="card-icon" src="/api/icon/${esc(s.np_comm_id)}/icon0_en-US.png" onerror="this.style.opacity=.2">
          <div style="min-width:0">
            <div class="card-title">${esc(s.title||s.np_comm_id)}</div>
            <div class="meta">
              ${s.title_id?`<span class="pill">${esc(s.title_id)}</span>`:''}
              <span class="pill">${esc(s.np_comm_id)}</span>
              ${s.ra_game_id?`<span class="pill">RA #${s.ra_game_id}</span>`:''}
            </div>
          </div>
        </div>
        <div class="bar-wrap">
          <div class="bar"><div style="width:${s.progress}%"></div></div>
          <div style="font-weight:700;font-size:13px;min-width:38px;text-align:right">${s.progress}%</div>
        </div>
        <div class="grades">
          <span class="g-p">P ${s.earned[0]}/${s.defined[0]}</span>
          <span class="g-g">G ${s.earned[1]}/${s.defined[1]}</span>
          <span class="g-s">S ${s.earned[2]}/${s.defined[2]}</span>
          <span class="g-b">B ${s.earned[3]}/${s.defined[3]}</span>
          <span style="margin-left:auto">${s.unlocked}/${s.total}</span>
        </div>
        <div class="actions">
          <button class="btn" onclick="viewSet('${esc(s.np_comm_id)}')">View Trophies</button>
          <button class="btn" onclick="openAssign('${esc(s.np_comm_id)}','${esc(s.title||s.np_comm_id)}','${esc(s.title_id||'')}',${s.ra_game_id||0})">Assign Title ID</button>
          ${s.title_id?`<button class="btn" onclick="syncOne('${esc(s.title_id)}',this)">Sync</button>`:''}
          <button class="btn btn-danger" onclick="deleteSet('${esc(s.title_id||s.np_comm_id)}','${esc(s.title||s.np_comm_id)}')">Delete</button>
        </div>
      </div>`).join('');
  }catch(e){grid.innerHTML='<div class="empty">Error: '+esc(e.message)+'</div>';}
}

async function viewSet(npwr){
  document.getElementById('modalTitle').textContent='Loading '+npwr+'...';
  document.getElementById('modalSub').textContent='';
  document.getElementById('modalBody').innerHTML='';
  document.getElementById('modalBg').style.display='flex';
  try{
    const d=await api('/api/sets/'+encodeURIComponent(npwr));
    document.getElementById('modalTitle').textContent=d.title||npwr;
    document.getElementById('modalSub').textContent=`${npwr} · ${d.unlocked}/${d.total} unlocked (${d.progress}%)`;
    const gMap={1:['Platinum','g-p'],2:['Gold','g-g'],3:['Silver','g-s'],4:['Bronze','g-b']};
    document.getElementById('modalBody').innerHTML=(d.trophies||[]).map(t=>{
      const [gn,gc]=gMap[t.grade]||['Bronze','g-b'];
      const idx=String(t.id).padStart(4,'0');
      const when=t.unlocked&&t.unlock_unix?new Date(t.unlock_unix*1000).toLocaleString():'';
      return `<div class="tr-row ${t.unlocked?'':'locked'}">
        <img class="tr-icon" src="/api/icon/${esc(npwr)}/trop${idx}.png" loading="lazy">
        <div class="tr-info">
          <div class="tr-name">${esc(t.name)} <span class="${gc}" style="font-size:12px;margin-left:6px">${gn}</span></div>
          <div class="tr-desc">${esc(t.detail)}</div>
          ${t.unlocked?`<div class="hint" style="color:var(--ok)">Unlocked${when?' · '+esc(when):''}</div>`:''}
        </div>
      </div>`;
    }).join('');
  }catch(e){document.getElementById('modalBody').innerHTML='<div class="empty">'+esc(e.message)+'</div>';}
}
function closeModal(){document.getElementById('modalBg').style.display='none';}

async function openAssign(npwr,title,curTid,raId){
  if(!forwarders.length){
    try{const d=await api('/api/forwarders');forwarders=d.forwarders||[];}catch(e){}
  }
  document.getElementById('modalTitle').textContent='Assign Title ID — '+title;
  document.getElementById('modalSub').textContent=`Connect ${npwr} to any installed forwarder or custom 9-char Title ID`;
  const opts='<option value="">-- Custom Title ID --</option>'+forwarders.map(f=>
    `<option value="${esc(f.title_id)}" ${f.title_id===curTid?'selected':''}>${esc(f.title)} (${esc(f.title_id)})</option>`
  ).join('');
  document.getElementById('modalBody').innerHTML=`
    <div>
      <label>Pick Installed Forwarder</label>
      <select id="assignFwdSel" onchange="if(this.value)document.getElementById('assignTid').value=this.value">${opts}</select>
      <label>Or Enter Title ID (9 chars, e.g. PPSA99750)</label>
      <input type="text" id="assignTid" maxlength="9" value="${esc(curTid)}" placeholder="PPSA99750">
      <div style="margin-top:14px;display:flex;gap:10px">
        <button class="btn btn-primary" onclick="submitAssign('${esc(npwr)}',${raId||0})">Save Assignment</button>
        <button class="btn" onclick="closeModal()">Cancel</button>
      </div>
    </div>`;
  document.getElementById('modalBg').style.display='flex';
}

async function submitAssign(npwr,raId){
  const tid=document.getElementById('assignTid').value.trim().toUpperCase();
  if(tid.length!==9){toast('Title ID must be 9 characters (e.g. PPSA99750)',true);return;}
  try{
    await api('/api/sets/assign',{
      method:'POST',headers:{'Content-Type':'application/json'},
      body:JSON.stringify({np_comm_id:npwr,title_id:tid,ra_game_id:raId})
    });
    toast(`Assigned ${npwr} -> ${tid}`);
    closeModal();
    forwarders=[];
    loadSets();
  }catch(e){toast(e.message,true);}
}

async function syncOne(tid,btn){
  btn.disabled=true;btn.textContent='Syncing...';
  try{
    const d=await api('/api/sets/'+encodeURIComponent(tid)+'/sync',{method:'POST'});
    toast(`${d.game_title||tid}: +${d.newly_unlocked} new (${d.total_unlocked} total)`);
    loadSets();
  }catch(e){toast(e.message,true);}
  finally{btn.disabled=false;btn.textContent='Sync';}
}

async function syncAll(){
  const btn=document.getElementById('btnSyncAll');
  btn.disabled=true;btn.textContent='Syncing...';
  try{
    const d=await api('/api/sync-all',{method:'POST'});
    toast(`Synced ${d.synced_games} game(s), +${d.newly_unlocked} new trophy(s)`);
    loadSets();
  }catch(e){toast(e.message,true);}
  finally{btn.disabled=false;btn.textContent='Sync All';}
}

async function deleteSet(id,name){
  if(!confirm(`Delete PS5 trophy set for "${name}" (${id})?`))return;
  try{
    await api('/api/sets/delete',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({id})});
    toast('Deleted trophy set for '+name);
    loadSets();
    forwarders=[];
  }catch(e){toast(e.message,true);}
}

async function loadForwarders(){
  const sel=document.getElementById('fwdSelect');
  sel.innerHTML='<option value="">Loading...</option>';
  try{
    const d=await api('/api/forwarders');
    forwarders=d.forwarders||[];
    sel.innerHTML='<option value="">-- Custom Title ID --</option>'+forwarders.map((f,i)=>
      `<option value="${i}">${esc(f.title)} (${esc(f.title_id)})${f.has_trophies?' [Has Trophies]':''}${f.ra_supported?'':' [Non-RA]'}</option>`
    ).join('');
  }catch(e){sel.innerHTML='<option value="">Failed to load</option>';}
}

function onFwdChange(){
  const idx=document.getElementById('fwdSelect').value;
  if(idx===''){document.getElementById('fwdHint').textContent='';return;}
  const f=forwarders[Number(idx)];
  document.getElementById('createTid').value=f.title_id;
  document.getElementById('searchQuery').value=f.title;
  document.getElementById('createTitle').value=f.title;
  if(f.console_id>0)document.getElementById('consoleSelect').value=String(f.console_id);
  if(f.ra_game_id>0)document.getElementById('createRaId').value=String(f.ra_game_id);
  document.getElementById('fwdHint').textContent=`Target: ${f.target||'unknown'} · ROM: ${f.rom_path||'none'}`;
}

async function searchRA(){
  const cid=document.getElementById('consoleSelect').value;
  const q=document.getElementById('searchQuery').value.trim();
  const box=document.getElementById('searchResults');
  const btn=document.getElementById('btnSearch');
  btn.disabled=true;btn.textContent='Searching...';
  try{
    const d=await api(`/api/ra/search?console_id=${encodeURIComponent(cid)}&q=${encodeURIComponent(q)}`);
    const cands=d.candidates||[];
    box.style.display='block';
    if(!cands.length){box.innerHTML='<div style="padding:12px;color:var(--muted)">No matching games found.</div>';return;}
    box.innerHTML=cands.map(c=>`<div class="res-item" onclick="pickGame(${c.ra_game_id},'${esc(c.title).replace(/'/g,"\\'")}',this)">
      <span><b>${esc(c.title)}</b> <span class="pill">#${c.ra_game_id}</span></span>
      <span style="color:var(--muted)">${c.num_achievements} ach</span>
    </div>`).join('');
  }catch(e){toast(e.message,true);}
  finally{btn.disabled=false;btn.textContent='Search';}
}

function pickGame(id,title,el){
  document.querySelectorAll('.res-item').forEach(x=>x.classList.remove('selected'));
  el.classList.add('selected');
  document.getElementById('createRaId').value=String(id);
  if(!document.getElementById('createTitle').value.trim())document.getElementById('createTitle').value=title;
}

async function createSet(){
  const title_id=document.getElementById('createTid').value.trim().toUpperCase();
  const ra_game_id=Number(document.getElementById('createRaId').value);
  const title_override=document.getElementById('createTitle').value.trim();
  if(title_id.length!==9){toast('Title ID must be 9 characters (e.g. PPSA99320)',true);return;}
  if(!ra_game_id){toast('Enter or pick a RetroAchievements Game ID',true);return;}
  const btn=document.getElementById('btnCreate');
  const st=document.getElementById('createStatus');
  btn.disabled=true;btn.textContent='Building TROPHY.UCP...';
  st.textContent='Downloading badges & building native PS5 trophy set (may take 10-30s)...';
  try{
    const d=await api('/api/sets/create',{
      method:'POST',headers:{'Content-Type':'application/json'},
      body:JSON.stringify({title_id,ra_game_id,title_override})
    });
    toast(`Created ${d.np_comm_id} (${d.trophy_count} trophies, ${d.unlocked_count} unlocked)`);
    st.textContent='Done!';
    loadSets();
    forwarders=[];
  }catch(e){toast(e.message,true);st.textContent='';}
  finally{btn.disabled=false;btn.textContent='Create Trophy Set';}
}

async function doBackup(){
  const btn=document.getElementById('btnBackup');btn.disabled=true;
  try{
    const d=await api('/api/backup',{method:'POST'});
    toast(`Backed up ${d.sets} retro trophy set(s)`);
  }catch(e){toast(e.message,true);}
  finally{btn.disabled=false;}
}

async function doRestore(){
  if(!confirm('Restore all backed-up retro trophy sets from /data/ps5-retro-trophies/backups/?'))return;
  const btn=document.getElementById('btnRestore');btn.disabled=true;
  try{
    const d=await api('/api/restore',{method:'POST'});
    toast(`Restored ${d.sets} retro trophy set(s)`);
    loadSets();
  }catch(e){toast(e.message,true);}
  finally{btn.disabled=false;}
}

async function loadSettings(){
  try{
    const d=await api('/api/settings');
    document.getElementById('setUser').value=d.ra_username||'';
    document.getElementById('setKey').value=d.ra_api_key||'';
    document.getElementById('setPort').value=d.web_port??9095;
    document.getElementById('setRoot').value=d.forwarders_root||'/data/homebrew';
    document.getElementById('setSyncExit').checked=!!d.sync_on_exit;
    document.getElementById('setPopups').checked=!!d.native_trophy_popups;
    document.getElementById('setHardcore').checked=!!d.hardcore_only;
    document.getElementById('setToast').checked=!!d.startup_toast;
    document.getElementById('detHint').textContent=d.detected_user
      ?`Auto-detected from ${d.detected_source}: ${d.detected_user}${d.detected_has_token?' (token found)':''}`
      :'No emulator RA login auto-detected on /data/';
  }catch(e){toast(e.message,true);}
}

async function saveSettings(){
  const body={
    ra_username:document.getElementById('setUser').value.trim(),
    ra_api_key:document.getElementById('setKey').value.trim(),
    web_port:Number(document.getElementById('setPort').value)||9095,
    forwarders_root:document.getElementById('setRoot').value.trim()||'/data/homebrew',
    sync_on_exit:document.getElementById('setSyncExit').checked,
    native_trophy_popups:document.getElementById('setPopups').checked,
    hardcore_only:document.getElementById('setHardcore').checked,
    startup_toast:document.getElementById('setToast').checked,
  };
  try{
    await api('/api/settings',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
    toast('Settings saved!');
  }catch(e){toast(e.message,true);}
}

async function loadLogs(){
  try{
    const d=await api('/api/logs');
    const b=document.getElementById('logBox');
    b.textContent=d.log||'(log is empty)';
    b.scrollTop=b.scrollHeight;
  }catch(e){}
}

loadStatus();
loadSets();
</script>
</body>
</html>
)HTML";

} // namespace web_ui
