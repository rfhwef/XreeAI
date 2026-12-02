#pragma once

#ifndef XREE_VERSION
#define XREE_VERSION "1.6.0"
#endif

inline const char* LOGO_SVG = R"XREE_SVG(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">
<defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1">
<stop offset="0" stop-color="#5b8cff"/><stop offset="0.55" stop-color="#7d6bff"/><stop offset="1" stop-color="#b45bff"/>
</linearGradient></defs>
<rect x="1.5" y="1.5" width="45" height="45" rx="12" fill="#0b0d13" stroke="url(#g)" stroke-width="1.4"/>
<path d="M15.5 15.5 L32.5 32.5 M32.5 15.5 L15.5 32.5" stroke="url(#g)" stroke-width="4.4" stroke-linecap="round"/>
<circle cx="24" cy="24" r="2.3" fill="#e9edf5"/>
</svg>)XREE_SVG";

inline const char* INDEX_HTML = R"XREE_HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>XreeAI</title>
<link rel="icon" href="/logo.svg">
<style>
:root{
  --bg:#07080b; --panel:#0e1015; --panel2:#12151c; --panel3:#171b24;
  --line:#1d2230; --line2:#2a3142;
  --text:#e9edf5; --dim:#8b95a9; --dim2:#5d677b;
  --accent:#5b8cff; --accent2:#a45bff; --ok:#35d07f; --bad:#ff5b6a; --warn:#ffb454;
  --mono: ui-monospace, "Cascadia Code", "JetBrains Mono", Consolas, monospace;
  --sans: "Segoe UI Variable", "Segoe UI", system-ui, sans-serif;
}
*{box-sizing:border-box}
html,body{height:100%}
body{margin:0;background:
  radial-gradient(1200px 600px at 85% -10%, rgba(91,140,255,.10), transparent 60%),
  radial-gradient(900px 500px at -10% 110%, rgba(164,91,255,.08), transparent 60%),
  var(--bg);
  color:var(--text);font:14px/1.5 var(--sans);overflow:hidden}
button,input,select,textarea{font:inherit;color:inherit}
button{cursor:pointer}
.hidden{display:none!important}
::selection{background:rgba(91,140,255,.35)}

header{display:flex;align-items:center;gap:22px;padding:0 22px;height:62px;
  border-bottom:1px solid var(--line);background:rgba(10,12,17,.72);backdrop-filter:blur(14px);
  position:relative;z-index:5}
.brand{display:flex;align-items:center;gap:11px;user-select:none}
.brand svg{width:32px;height:32px;filter:drop-shadow(0 0 12px rgba(91,140,255,.35))}
.brand .name{font-weight:650;font-size:17px;letter-spacing:.2px}
.brand .name b{background:linear-gradient(90deg,var(--accent),var(--accent2));-webkit-background-clip:text;background-clip:text;color:transparent}
.brand .ver{font:11px var(--mono);color:var(--dim2);border:1px solid var(--line);border-radius:20px;padding:1px 8px}
nav.tabs{display:flex;gap:2px;background:var(--panel2);border:1px solid var(--line);border-radius:12px;padding:3px}
nav.tabs button{background:transparent;border:0;color:var(--dim);padding:7px 18px;border-radius:9px;font-weight:550;transition:.15s}
nav.tabs button:hover{color:var(--text)}
nav.tabs button.active{background:var(--panel3);color:var(--text);box-shadow:inset 0 0 0 1px var(--line2)}
.spacer{flex:1}
.chip{display:flex;align-items:center;gap:8px;font-size:12px;color:var(--dim);border:1px solid var(--line);background:var(--panel2);padding:6px 12px;border-radius:20px}
.dot{width:7px;height:7px;border-radius:50%;background:var(--dim2);box-shadow:0 0 0 3px rgba(255,255,255,.03)}
.dot.on{background:var(--ok);box-shadow:0 0 10px rgba(53,208,127,.55)}

main{height:calc(100% - 62px);position:relative}
.view{position:absolute;inset:0;display:none;overflow:hidden}
.view.active{display:flex}

/* ---------- chat ---------- */
.chat-side{width:268px;flex:none;border-right:1px solid var(--line);background:rgba(11,13,19,.55);
  padding:18px;display:flex;flex-direction:column;gap:14px;overflow-y:auto}
.chat-side .label,.field label,.grid2 label{display:block;font-size:11px;letter-spacing:.8px;text-transform:uppercase;color:var(--dim2);margin-bottom:6px;font-weight:600}
.seg{display:flex;background:var(--panel2);border:1px solid var(--line);border-radius:10px;padding:3px}
.seg button{flex:1;background:none;border:0;color:var(--dim);padding:7px 0;border-radius:8px;font-weight:550;font-size:13px}
.seg button.active{background:var(--panel3);color:var(--text);box-shadow:inset 0 0 0 1px var(--line2)}
select,input[type=text],input[type=password],input[type=number],textarea{
  width:100%;background:var(--panel2);border:1px solid var(--line);border-radius:9px;padding:9px 11px;color:var(--text);outline:none}
select:focus,input:focus,textarea:focus{border-color:rgba(91,140,255,.55);box-shadow:0 0 0 3px rgba(91,140,255,.12)}
input,textarea,select{background-color:#12151c}
input::placeholder,textarea::placeholder{color:#5d677b}
input:-webkit-autofill,input:-webkit-autofill:hover,input:-webkit-autofill:focus,textarea:-webkit-autofill{
  -webkit-box-shadow:0 0 0 1000px #12151c inset!important;-webkit-text-fill-color:var(--text)!important;caret-color:var(--text);transition:background-color 9999s 0s}
.model-row{display:flex;gap:6px}
.model-row input{flex:1;font-family:var(--mono);font-size:12.5px}
.icon-btn{flex:none;width:38px;border:1px solid var(--line);background:var(--panel2);border-radius:9px;color:var(--dim);display:grid;place-items:center}
.icon-btn:hover{color:var(--text);border-color:var(--line2)}
.icon-btn svg{width:15px;height:15px}
.range-row{display:flex;align-items:center;gap:10px}
input[type=range]{flex:1;accent-color:var(--accent)}
.range-val{font:12px var(--mono);color:var(--dim);width:34px;text-align:right}
.toggle{display:flex;align-items:center;gap:10px;cursor:pointer;user-select:none;padding:2px 0}
.toggle input{display:none}
.toggle .track{width:34px;height:19px;border-radius:12px;background:var(--panel3);border:1px solid var(--line2);position:relative;transition:.18s;flex:none}
.toggle .track::after{content:"";position:absolute;top:2px;left:2px;width:13px;height:13px;border-radius:50%;background:var(--dim);transition:.18s}
.toggle input:checked + .track{background:rgba(91,140,255,.28);border-color:rgba(91,140,255,.6)}
.toggle input:checked + .track::after{left:17px;background:var(--accent)}
.toggle span.txt{font-size:13px;color:var(--dim)}
.side-note{margin-top:auto;font:11.5px/1.6 var(--mono);color:var(--dim2);border-top:1px solid var(--line);padding-top:12px;word-break:break-word}
.side-note b{color:var(--dim);font-weight:500}
.btn{background:linear-gradient(180deg,#6a96ff,#4f7cf0);border:1px solid rgba(120,160,255,.6);color:#fff;border-radius:10px;padding:9px 18px;font-weight:600;transition:.15s;box-shadow:0 6px 18px -8px rgba(91,140,255,.7)}
.btn:hover{filter:brightness(1.08)}
.btn:disabled{opacity:.45;cursor:default;filter:none}
.btn.ghost{background:var(--panel2);border:1px solid var(--line2);color:var(--dim);box-shadow:none;font-weight:550}
.btn.ghost:hover{color:var(--text)}
.btn.danger{background:rgba(255,91,106,.14);border-color:rgba(255,91,106,.5);color:#ff8b96;box-shadow:none}

.chat-main{flex:1;display:flex;flex-direction:column;min-width:0}
.messages{flex:1;overflow-y:auto;padding:30px 0 20px;scroll-behavior:smooth}
.msg{max-width:860px;margin:0 auto 22px;padding:0 26px;display:flex;gap:14px}
.avatar{flex:none;width:30px;height:30px;border-radius:9px;display:grid;place-items:center;font-size:12px;font-weight:700;
  border:1px solid var(--line2);background:var(--panel2);color:var(--dim);margin-top:2px}
.msg.user .avatar{background:rgba(91,140,255,.14);border-color:rgba(91,140,255,.35);color:#a9c2ff}
.msg.assistant .avatar{background:linear-gradient(135deg,rgba(91,140,255,.24),rgba(164,91,255,.24));border-color:rgba(140,120,255,.4);color:#cdb8ff}
.body{flex:1;min-width:0}
.who{font-size:12px;font-weight:600;color:var(--dim);margin-bottom:5px;display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.who .route{font:11px var(--mono);color:var(--accent);background:rgba(91,140,255,.1);border:1px solid rgba(91,140,255,.28);
  border-radius:20px;padding:1px 9px;font-weight:500}
.who .stat{font:11px var(--mono);color:var(--dim2)}
.content{font-size:14.5px;line-height:1.66;word-wrap:break-word}
.content p{margin:0 0 10px}
.content h1,.content h2,.content h3{margin:14px 0 8px;line-height:1.3}
.content code{font:12.5px var(--mono);background:var(--panel3);border:1px solid var(--line);border-radius:5px;padding:1px 5px}
.content pre{font:12.5px/1.55 var(--mono);background:#0a0c11;border:1px solid var(--line);border-radius:10px;padding:13px 15px;overflow-x:auto;margin:10px 0}
.content pre code{background:none;border:0;padding:0}
.content a{color:#8fb2ff;text-decoration:none;border-bottom:1px solid rgba(143,178,255,.3)}
.content blockquote{border-left:2px solid var(--line2);margin:10px 0;padding:2px 0 2px 13px;color:var(--dim)}
.msg.user .content{color:#dfe6f2}
.trace{font:11px/1.7 var(--mono);color:var(--dim2);margin-top:7px;display:flex;flex-direction:column;gap:1px}
.trace .failed{color:#b96a72}
.trace .ok{color:#4d9e74}
.searchbox{margin-top:9px;border:1px solid var(--line);background:var(--panel2);border-radius:9px;padding:9px 12px;font-size:12px}
.searchbox .st{color:var(--dim2);font-size:10.5px;text-transform:uppercase;letter-spacing:.8px;margin-bottom:5px}
.searchbox a{display:block;color:#8fb2ff;text-decoration:none;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;font-size:12px}
.msg-tools{display:flex;gap:4px;margin-top:8px;opacity:0;transition:.15s}
.msg:hover .msg-tools{opacity:1}
.msg-tools button{background:none;border:1px solid transparent;color:var(--dim2);border-radius:6px;padding:2px 8px;font-size:11px}
.msg-tools button:hover{color:var(--text);border-color:var(--line2)}
.typing{display:inline-flex;gap:4px;padding:5px 0}
.typing i{width:6px;height:6px;border-radius:50%;background:var(--dim);animation:bounce 1.1s infinite}
.typing i:nth-child(2){animation-delay:.15s}.typing i:nth-child(3){animation-delay:.3s}
@keyframes bounce{0%,60%,100%{transform:translateY(0);opacity:.35}30%{transform:translateY(-4px);opacity:1}}
.errorline{color:#ff8b96;font-size:13px;border:1px solid rgba(255,91,106,.32);background:rgba(255,91,106,.07);padding:9px 12px;border-radius:9px;margin-top:8px}

.composer{padding:10px 26px 20px;background:linear-gradient(180deg,transparent,rgba(7,8,11,.85) 30%)}
.composer-inner{max-width:860px;margin:0 auto}
.composer-box{border:1px solid var(--line2);background:var(--panel);border-radius:14px;padding:10px 12px 8px;transition:.15s;box-shadow:0 12px 40px -20px rgba(0,0,0,.9)}
.composer-box:focus-within{border-color:rgba(91,140,255,.5);box-shadow:0 0 0 3px rgba(91,140,255,.1),0 12px 40px -20px rgba(0,0,0,.9)}
.composer textarea{width:100%;background:none;border:0;resize:none;outline:none;min-height:48px;max-height:220px;padding:6px 4px;font-size:14.5px}
.composer-row{display:flex;align-items:center;gap:10px;padding:4px 2px 2px}
.composer-row .hint{font-size:11px;color:var(--dim2);flex:1}

/* ---------- manage ---------- */
.page{flex:1;overflow-y:auto;padding:26px 30px 60px}
.page-inner{max-width:1180px;margin:0 auto}
.page-head{display:flex;align-items:center;gap:14px;margin-bottom:18px;flex-wrap:wrap}
.search-filter{flex:1;max-width:340px;position:relative}
.search-filter input{padding-left:34px}
.search-filter svg{position:absolute;left:11px;top:50%;transform:translateY(-50%);width:15px;height:15px;color:var(--dim2)}
.count{font-size:12px;color:var(--dim2);font-family:var(--mono)}
.fchips{display:flex;gap:7px;flex-wrap:wrap}
.fchip{display:inline-flex;align-items:center;gap:6px;font-size:12px;color:var(--dim);background:var(--panel2);border:1px solid var(--line);border-radius:20px;padding:5px 12px;cursor:pointer;transition:.15s;white-space:nowrap}
.fchip:hover{color:var(--text);border-color:var(--line2)}
.fchip.on{color:#0a0e16;background:var(--accent);border-color:var(--accent);font-weight:600}
.prov-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(330px,1fr));gap:12px}
.prov{background:var(--panel);border:1px solid var(--line);border-radius:13px;padding:14px 15px;display:flex;flex-direction:column;gap:9px;transition:.15s}
.prov:hover{border-color:var(--line2)}
.prov.enabled{border-color:rgba(91,140,255,.3);background:linear-gradient(180deg,rgba(91,140,255,.045),transparent 40%),var(--panel)}
.prov-head{display:flex;align-items:center;gap:9px}
.pdot{width:7px;height:7px;border-radius:50%;background:var(--dim2);flex:none}
.prov.enabled .pdot{background:var(--ok);box-shadow:0 0 8px rgba(53,208,127,.5)}
.pname{font-weight:600;font-size:14px;flex:1;display:flex;align-items:baseline;gap:8px;min-width:0}
.pname .pid{font:10.5px var(--mono);color:var(--dim2);font-weight:400}
.badge{font:10px var(--mono);padding:1px 7px;border-radius:20px;border:1px solid var(--line2);color:var(--dim);text-transform:uppercase;letter-spacing:.5px}
.badge.chat{color:#9db8ff;border-color:rgba(91,140,255,.35);background:rgba(91,140,255,.08)}
.badge.horde{color:#c7a6ff;border-color:rgba(164,91,255,.35);background:rgba(164,91,255,.08)}
.badge.search{color:#6fd8b0;border-color:rgba(53,208,127,.3);background:rgba(53,208,127,.07)}
.badge.tts{color:#ffd08a;border-color:rgba(255,180,84,.3);background:rgba(255,180,84,.07)}
.badge.vector,.badge.other{color:var(--dim2)}
.switch{flex:none;position:relative;width:34px;height:19px;cursor:pointer}
.switch input{display:none}
.switch .tr{position:absolute;inset:0;border-radius:12px;background:var(--panel3);border:1px solid var(--line2);transition:.18s}
.switch .tr::after{content:"";position:absolute;top:2px;left:2px;width:13px;height:13px;border-radius:50%;background:var(--dim);transition:.18s}
.switch input:checked + .tr{background:rgba(91,140,255,.3);border-color:rgba(91,140,255,.6)}
.switch input:checked + .tr::after{left:17px;background:#cfe0ff}
.prow{display:flex;gap:6px}
.prow input{font-size:12.5px}
.prow input.mono{font-family:var(--mono);font-size:11.5px}
.pfoot{display:flex;align-items:center;gap:10px;font-size:11.5px;color:var(--dim2)}
.pfoot .test{background:var(--panel2);border:1px solid var(--line);border-radius:7px;padding:4px 11px;font-size:11.5px;color:var(--dim)}
.pfoot .test:hover{color:var(--text);border-color:var(--line2)}
.ptest{flex:1;font:11px var(--mono);word-break:break-word}
.ptest.ok{color:var(--ok)}
.ptest.bad{color:var(--bad)}
.pkeys{margin-left:auto;color:var(--accent);text-decoration:none;font-size:11.5px;white-space:nowrap}
.pkeys:hover{text-decoration:underline}
.eye{flex:none;width:36px;background:var(--panel2);border:1px solid var(--line);border-radius:7px;color:var(--dim2);font-size:10px}
.eye:hover{color:var(--text)}
.clear-key{flex:none;background:none;border:0;color:var(--dim2);font-size:11px;padding:0 4px}
.clear-key:hover{color:var(--bad)}
.note{font-size:11px;color:var(--dim2);line-height:1.45}
.btn.sm{padding:6px 12px;font-size:12px;border-radius:8px}
.keyio{display:flex;gap:8px;align-items:center;flex-wrap:wrap}
.del-prov{flex:none;background:none;border:1px solid var(--line2);border-radius:7px;color:var(--dim2);width:24px;height:24px;font-size:15px;line-height:1;padding:0}
.del-prov:hover{color:var(--bad);border-color:rgba(255,91,106,.5)}
.custom-form{margin-bottom:14px}
.custom-form .grid2{align-items:end}
.custom-form label{display:block;font-size:11.5px;color:var(--dim);margin-bottom:5px}
.custom-form input,.custom-form select{width:100%}
.custom-form .cf-msg{font-size:12px;color:var(--dim2);margin-left:2px}

/* ---------- shared cards ---------- */
.card{background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:20px 22px;margin-bottom:16px}
.h2{font-size:15px;font-weight:650;margin:0 0 3px}
.sub{font-size:12.5px;color:var(--dim);margin:0 0 14px;line-height:1.55}
.sub code,.side-note code{font:11.5px var(--mono);background:var(--panel3);border:1px solid var(--line);border-radius:5px;padding:1px 5px}
.grid2{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:14px}
.row{display:flex;align-items:center;gap:10px;flex-wrap:wrap}
.row+.row{margin-top:12px}
.pill{font:11px var(--mono);padding:3px 11px;border-radius:20px;border:1px solid var(--line2);color:var(--dim)}
.pill.on{color:var(--ok);border-color:rgba(53,208,127,.4);background:rgba(53,208,127,.08)}
.pill.off{color:var(--dim2)}
textarea.mono{font:12.5px/1.7 var(--mono);resize:vertical}
.code-hint{font:11px var(--mono);color:var(--dim2);margin-top:8px}
.snippet{font:12px/1.65 var(--mono);background:#0a0c11;border:1px solid var(--line);border-radius:10px;padding:15px 17px;overflow-x:auto;color:#c9d4e6;margin:0;white-space:pre}
.stabs{display:flex;gap:4px;margin-bottom:12px;flex-wrap:wrap}
.stabs button{background:var(--panel2);border:1px solid var(--line);color:var(--dim);border-radius:7px;padding:5px 12px;font-size:12px}
.stabs button.active{color:var(--text);border-color:var(--line2);background:var(--panel3)}
.quota-grid{display:flex;flex-direction:column;gap:6px;min-width:640px}
.quota-wrap{overflow-x:auto}
.qrow{display:grid;grid-template-columns:1.3fr repeat(4,1fr) 84px;gap:8px;align-items:center}
.qrow input{width:100%;padding:5px 7px;font-size:12px}
.qhead{font-size:10px;letter-spacing:.8px;text-transform:uppercase;color:var(--dim2);font-weight:600}
.qname{font-size:12px;font-weight:550;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.qused{font-size:10.5px;color:var(--dim2);font-variant-numeric:tabular-nums;white-space:nowrap}
.qpaused{color:#ff8b96}
.endpoint{display:flex;align-items:center;gap:8px;font:12px var(--mono);color:var(--dim);padding:7px 0;border-bottom:1px solid var(--line)}
.endpoint:last-child{border-bottom:0}
.endpoint .m{color:var(--ok);font-size:10px;width:44px;flex:none}
.endpoint code{flex:1;color:#b9c6dc;background:none;border:0;padding:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.copy{background:none;border:1px solid var(--line);color:var(--dim2);border-radius:6px;padding:2px 8px;font-size:10.5px}
.copy:hover{color:var(--text)}
.warnline{font-size:12px;color:var(--warn);margin-top:10px}

/* ---------- update bar ---------- */
.update-bar{display:flex;align-items:center;gap:12px;padding:8px 22px;font-size:12.5px;background:linear-gradient(90deg,rgba(91,140,255,.14),rgba(180,91,255,.12));border-bottom:1px solid var(--line)}
.update-bar a{color:#9db8ff;font-weight:600;text-decoration:none}
.update-bar a:hover{text-decoration:underline}
.update-bar button{margin-left:auto;background:none;border:0;color:var(--dim);font-size:18px;line-height:1;cursor:pointer}
.update-bar button:hover{color:var(--text)}

/* ---------- usage ---------- */
.usg-stats{display:grid;grid-template-columns:repeat(auto-fit,minmax(140px,1fr));gap:12px;margin-bottom:16px}
.usg-stat{background:var(--panel2);border:1px solid var(--line);border-radius:12px;padding:14px 16px}
.usg-stat .n{font-size:24px;font-weight:650;letter-spacing:-.5px}
.usg-stat .l{font-size:11px;color:var(--dim);margin-top:2px;text-transform:uppercase;letter-spacing:.6px}
.usg-log{width:100%;border-collapse:collapse;font-size:12px}
.usg-log th{text-align:left;color:var(--dim);font-weight:600;padding:6px 10px;border-bottom:1px solid var(--line);font-size:10.5px;text-transform:uppercase;letter-spacing:.6px}
.usg-log td{padding:7px 10px;border-bottom:1px solid var(--line);vertical-align:top}
.usg-log tr:last-child td{border-bottom:0}
.usg-log .ok{color:var(--ok)}
.usg-log .bad{color:#ff8f9a}
.usg-log code{font:11px var(--mono);color:#b9c6dc}
.health{font:10.5px var(--mono);color:var(--dim2);margin-left:2px}
.health.ok{color:var(--ok)}
.health.bad{color:#ff8f9a}

/* ---------- toast ---------- */
#toasts{position:fixed;right:22px;bottom:22px;display:flex;flex-direction:column;gap:8px;z-index:100}
.toast{background:var(--panel3);border:1px solid var(--line2);border-radius:10px;padding:10px 15px;font-size:12.5px;box-shadow:0 14px 34px -14px rgba(0,0,0,.85);animation:tin .18s ease;max-width:380px}
.toast.bad{border-color:rgba(255,91,106,.45);color:#ffb3ba}
.toast.ok{border-color:rgba(53,208,127,.4);color:#9de8c0}
@keyframes tin{from{transform:translateY(8px);opacity:0}to{transform:none;opacity:1}}

@media (max-width:900px){
  .chat-side{display:none}
  .msg{padding:0 16px}
  .composer{padding:8px 14px 16px}
  header{gap:12px;padding:0 14px}
  nav.tabs button{padding:7px 12px}
  .brand .ver{display:none}
}
</style>
</head>
<body>
<header>
  <div class="brand">
    <svg viewBox="0 0 48 48" aria-hidden="true">
      <defs><linearGradient id="lg" x1="0" y1="0" x2="1" y2="1">
        <stop offset="0" stop-color="#5b8cff"/><stop offset=".55" stop-color="#7d6bff"/><stop offset="1" stop-color="#b45bff"/>
      </linearGradient></defs>
      <rect x="1.5" y="1.5" width="45" height="45" rx="12" fill="#0b0d13" stroke="url(#lg)" stroke-width="1.4"/>
      <path d="M15.5 15.5 L32.5 32.5 M32.5 15.5 L15.5 32.5" stroke="url(#lg)" stroke-width="4.4" stroke-linecap="round"/>
      <circle cx="24" cy="24" r="2.3" fill="#e9edf5"/>
    </svg>
    <span class="name">Xree<b>AI</b></span>
    <span class="ver" id="verChip">v1.0</span>
  </div>
  <nav class="tabs" id="tabs">
    <button data-tab="chat" class="active">Chat</button>
    <button data-tab="manage">Manage</button>
    <button data-tab="server">Server</button>
    <button data-tab="usage">Usage</button>
    <button data-tab="settings">Settings</button>
  </nav>
  <div class="spacer"></div>
  <div class="chip"><span class="dot" id="srvDot"></span><span id="srvChip">Server off</span></div>
</header>
<div id="updateBar" class="update-bar hidden">
  <span id="updateText"></span>
  <a id="updateLink" href="#" target="_blank" rel="noopener">Get it</a>
  <button id="updateDismiss" title="Dismiss">&times;</button>
</div>

<main>
  <!-- ================= CHAT ================= -->
  <section id="view-chat" class="view active">
    <aside class="chat-side">
      <div class="field">
        <label>Routing</label>
        <div class="seg" id="modeSeg">
          <button data-mode="chain" class="active">Chain</button>
          <button data-mode="direct">Direct</button>
        </div>
      </div>
      <div class="field" id="directBox" style="opacity:.4;pointer-events:none">
        <label>Provider</label>
        <select id="providerSel"></select>
      </div>
      <div class="field" id="modelBox" style="opacity:.4;pointer-events:none">
        <label>Model</label>
        <div class="model-row">
          <input id="modelInput" list="modelList" placeholder="model id" spellcheck="false">
          <button class="icon-btn" id="refreshModels" title="Refresh model list">
            <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><path d="M21 12a9 9 0 1 1-2.6-6.4M21 3v6h-6"/></svg>
          </button>
          <datalist id="modelList"></datalist>
        </div>
      </div>
      <div class="field">
        <label>Temperature</label>
        <div class="range-row"><input type="range" id="temp" min="0" max="2" step="0.05" value="0.7"><span class="range-val" id="tempVal">0.70</span></div>
      </div>
      <div class="field">
        <label>Max tokens</label>
        <input type="number" id="maxTok" min="64" max="65536" step="64" value="2048">
      </div>
      <label class="toggle">
        <input type="checkbox" id="webToggle"><span class="track"></span>
        <span class="txt">Web search grounding</span>
      </label>
      <button class="btn ghost" id="newChat">New chat</button>
      <div class="side-note" id="chainPreview"></div>
    </aside>
    <section class="chat-main">
      <div class="messages" id="messages"></div>
      <div class="composer">
        <div class="composer-inner">
          <div class="composer-box">
            <textarea id="input" rows="1" placeholder="Message XreeAI..."></textarea>
            <div class="composer-row">
              <span class="hint">Enter to send &middot; Shift+Enter newline</span>
              <button class="btn ghost hidden" id="stopBtn">Stop</button>
              <button class="btn" id="sendBtn">Send</button>
            </div>
          </div>
        </div>
      </div>
    </section>
  </section>

  <!-- ================= MANAGE ================= -->
  <section id="view-manage" class="view">
    <div class="page"><div class="page-inner">
      <div class="page-head">
        <div class="search-filter">
          <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><circle cx="11" cy="11" r="7"/><path d="m20 20-3.5-3.5"/></svg>
          <input type="text" id="provFilter" placeholder="Filter providers...">
        </div>
        <div class="fchips" id="provFilters">
          <button class="fchip" data-f="nocard" title="no credit card required">No credit card</button>
          <button class="fchip" data-f="added" title="API key already saved">Already added</button>
          <button class="fchip" data-f="enabled" title="enabled providers">Enabled</button>
        </div>
        <span class="count" id="provCount"></span>
        <div class="keyio">
          <button class="btn ghost sm" id="keysExport">Export keys</button>
          <button class="btn ghost sm" id="keysImport">Import keys</button>
          <button class="btn ghost sm" id="customAdd">+ Custom provider</button>
          <input type="file" id="keysFile" accept=".json,application/json" class="hidden">
        </div>
      </div>
      <div class="card custom-form hidden" id="customForm">
        <div class="h2">Add a custom provider</div>
        <div class="sub" style="margin:0 0 14px">Any OpenAI-compatible or Anthropic-compatible endpoint. The key is stored locally and used across the fallback chain.</div>
        <div class="grid2">
          <div><label>Display name</label><input id="cfName" placeholder="My Provider"></div>
          <div><label>API type</label><select id="cfApi"><option value="openai">OpenAI-compatible</option><option value="anthropic">Anthropic-compatible</option></select></div>
          <div><label>Base URL</label><input id="cfBase" class="mono" spellcheck="false" placeholder="https://api.example.com/v1"></div>
          <div><label>API key</label><input id="cfKey" type="password" autocomplete="new-password" placeholder="optional"></div>
        </div>
        <div class="row" style="margin-top:14px">
          <button class="btn sm" id="cfSave">Add provider</button>
          <button class="btn ghost sm" id="cfCancel">Cancel</button>
          <span class="cf-msg" id="cfMsg"></span>
        </div>
      </div>
      <div class="prov-grid" id="provList"></div>
    </div></div>
  </section>

  <!-- ================= SERVER ================= -->
  <section id="view-server" class="view">
    <div class="page"><div class="page-inner" style="max-width:900px">
      <div class="card">
        <div class="row" style="margin-bottom:14px">
          <div style="flex:1">
            <div class="h2">Local API server</div>
            <div class="sub" style="margin:0">OpenAI- and Anthropic-compatible endpoints, routed through your chain with fallback.</div>
          </div>
          <span class="pill off" id="srvPill">stopped</span>
        </div>
        <div class="grid2">
          <label>Port <input type="number" id="srvPort" min="1024" max="65535"></label>
          <label>Bind address
            <select id="srvHost">
              <option value="127.0.0.1">127.0.0.1 — local only</option>
              <option value="0.0.0.0">0.0.0.0 — LAN</option>
            </select>
          </label>
          <label>Bearer token <input type="text" id="srvToken" placeholder="optional"></label>
        </div>
        <label class="toggle" style="margin-top:14px">
          <input type="checkbox" id="srvAuto"><span class="track"></span><span class="txt">Start with XreeAI</span>
        </label>
        <div class="row" style="margin-top:16px">
          <button class="btn ghost" id="srvApply">Apply</button>
          <button class="btn" id="srvToggle">Start server</button>
          <span class="count" id="srvMsg"></span>
        </div>
        <div id="srvEndpoints" style="margin-top:14px"></div>
      </div>
      <div class="card">
        <div class="h2">Connect a client</div>
        <div class="sub">Use model <code>auto</code> or <code>xree</code> to route through the chain, or <code>provider:model</code> to pin a route.</div>
        <div class="stabs" id="snipTabs">
          <button data-snip="openai" class="active">OpenAI / curl</button>
          <button data-snip="python">Python (openai)</button>
          <button data-snip="anthropic">Anthropic (claude)</button>
          <button data-snip="js">JavaScript</button>
        </div>
        <pre class="snippet" id="snippet"></pre>
      </div>
      <div class="card">
        <div class="h2">One-click client setup</div>
        <div class="sub">Copy a ready config for the tool you use. Model <code>auto</code> routes through your chain; <code>provider:model</code> pins one route.</div>
        <div class="stabs" id="clientTabs">
          <button data-client="claude" class="active">Claude Code</button>
          <button data-client="qoder">Qoder</button>
          <button data-client="opencode">OpenCode</button>
          <button data-client="kilo">Kilo Code</button>
          <button data-client="cline">Cline</button>
          <button data-client="roo">Roo Code</button>
          <button data-client="pi">Pi</button>
          <button data-client="codex">Codex CLI</button>
          <button data-client="cursor">Cursor</button>
          <button data-client="aider">Aider</button>
          <button data-client="continue">Continue</button>
          <button data-client="zed">Zed</button>
          <button data-client="jetbrains">JetBrains</button>
        </div>
        <div class="sub" id="clientDesc" style="margin:0 0 10px"></div>
        <pre class="snippet" id="clientSnip"></pre>
        <div class="row" style="margin-top:12px;gap:8px">
          <button class="btn sm" id="clientCopy">Copy config</button>
          <button class="btn ghost sm" id="clientDownload">Download file</button>
          <span class="count" id="clientMsg"></span>
        </div>
      </div>
    </div></div>
  </section>

  <!-- ================= USAGE ================= -->
  <section id="view-usage" class="view">
    <div class="page"><div class="page-inner" style="max-width:1000px">
      <div class="card">
        <div class="row" style="margin-bottom:14px">
          <div style="flex:1">
            <div class="h2">Usage</div>
            <div class="sub" style="margin:0">Requests handled by this instance across chat, embeddings, images and audio. Today's counts reset at local midnight.</div>
          </div>
          <button class="btn ghost sm" id="usageRefresh">Refresh</button>
        </div>
        <div class="usg-stats" id="usageStats"></div>
        <div class="h2" style="margin:22px 0 10px;font-size:13px">Per-provider</div>
        <div style="overflow-x:auto">
          <table class="usg-log">
            <thead><tr><th>Provider</th><th>Requests</th><th>Failures</th><th>p50</th><th>p95</th><th>Avg TTFT</th></tr></thead>
            <tbody id="usageProviders"></tbody>
          </table>
        </div>
        <div class="h2" style="margin:22px 0 10px;font-size:13px">Recent requests</div>
        <div style="overflow-x:auto">
          <table class="usg-log">
            <thead><tr><th>Time</th><th>Kind</th><th>Provider</th><th>Model</th><th>Status</th><th>Latency</th><th>TTFT</th><th>Tokens</th></tr></thead>
            <tbody id="usageLog"></tbody>
          </table>
        </div>
        <div class="row" style="margin:26px 0 10px;align-items:center">
          <div style="flex:1">
            <div class="h2" style="font-size:13px;margin:0">Request inspector</div>
            <div class="sub" style="margin:2px 0 0">The exact upstream body sent to each provider for the last 50 attempts. Replay re-sends it to the same provider and model.</div>
          </div>
          <button class="btn ghost sm" id="inspRefresh">Refresh</button>
        </div>
        <div style="overflow-x:auto">
          <table class="usg-log">
            <thead><tr><th>Time</th><th>Provider</th><th>Model</th><th>Status</th><th>Latency</th><th></th></tr></thead>
            <tbody id="inspList"></tbody>
          </table>
        </div>
      </div>
    </div></div>
  </section>

  <!-- ================= SETTINGS ================= -->
  <section id="view-settings" class="view">
    <div class="page"><div class="page-inner" style="max-width:900px">
      <div class="card">
        <div class="h2">Fallback chain</div>
        <div class="sub">One model per line. The app tries each in order and moves to the next when a provider fails, times out or returns nothing. A bare model name is tried across every enabled provider; <code>provider:model</code> pins one provider.</div>
        <textarea id="chainBox" class="mono" rows="8" spellcheck="false" placeholder="deepseek-4.1-flash&#10;glm-5.3-flash&#10;groq:llama-3.3-70b-versatile"></textarea>
        <div class="chain-list" id="chainList"></div>
        <div class="code-hint">drag to reorder &nbsp;·&nbsp; example: openrouter:deepseek/deepseek-chat &nbsp;·&nbsp; groq:llama-3.3-70b-versatile &nbsp;·&nbsp; glm-5.3-flash</div>
      </div>
      <div class="card">
        <div class="h2">Defaults</div>
        <div class="grid2" style="margin-bottom:14px">
          <label>Temperature <input type="number" id="setTemp" min="0" max="2" step="0.05"></label>
          <label>Max tokens <input type="number" id="setMaxTok" min="1" max="65536"></label>
          <label>Request timeout (ms) <input type="number" id="setTimeout" min="5000" max="600000" step="1000"></label>
          <label>Search provider <select id="setSearchProv"></select></label>
        </div>
        <label style="display:block;margin-bottom:6px;font-size:11px;letter-spacing:.8px;text-transform:uppercase;color:var(--dim2);font-weight:600">System prompt</label>
        <textarea id="setSystem" rows="4" placeholder="Optional system prompt prepended to every chat"></textarea>
        <label class="toggle" style="margin-top:14px">
          <input type="checkbox" id="setWeb"><span class="track"></span><span class="txt">Web search grounding on by default</span>
        </label>
        <label class="toggle" style="margin-top:12px">
          <input type="checkbox" id="setVision"><span class="track"></span><span class="txt">Vision fallback — route image inputs to vision-capable models</span>
        </label>
        <label class="toggle" style="margin-top:12px">
          <input type="checkbox" id="setLogin"><span class="track"></span><span class="txt">Launch XreeAI when I sign in to Windows</span>
        </label>
        <label class="toggle" style="margin-top:12px">
          <input type="checkbox" id="setAutoUpdate"><span class="track"></span><span class="txt">Auto-update — replace the exe with a newer release at startup (data/ and keys are kept)</span>
        </label>
        <label class="toggle" style="margin-top:12px">
          <input type="checkbox" id="setCatalog"><span class="track"></span><span class="txt">Live catalog feed — pick up new providers and model fixes at startup, free</span>
        </label>
        <label class="toggle" style="margin-top:12px">
          <input type="checkbox" id="setCache"><span class="track"></span><span class="txt">Response cache — reuse identical non-stream chat completions for 10 minutes</span>
        </label>
        <label class="toggle" style="margin-top:12px">
          <input type="checkbox" id="setSem"><span class="track"></span><span class="txt">Semantic cache — also serve near-duplicate prompts (off by default; costs a little accuracy)</span>
        </label>
        <label class="toggle" style="margin-top:12px">
          <input type="checkbox" id="setToolShim"><span class="track"></span><span class="txt">Tool-call shim — coerce text-embedded or malformed tool calls into real <code>tool_calls</code></span>
        </label>
        <label class="toggle" style="margin-top:12px">
          <input type="checkbox" id="setCtx"><span class="track"></span><span class="txt">Context reroute — retry context-overflow errors on a long-context provider</span>
        </label>
        <label class="toggle" style="margin-top:12px">
          <input type="checkbox" id="setReqLog"><span class="track"></span><span class="txt">Request log — write a rotating JSONL log of every upstream call</span>
        </label>
        <div class="grid2" style="margin-top:14px">
          <label>Semantic threshold (0.5–1.0) <input type="number" id="setSemThresh" min="0.5" max="1" step="0.01"></label>
          <label>Daily token budget (0 = off) <input type="number" id="setBudget" min="0" max="1000000000" step="1000"></label>
        </div>
        <div class="row" style="margin-top:10px;gap:10px;align-items:center">
          <button class="btn ghost sm" id="catalogRefresh">Refresh catalog now</button>
          <span class="count" id="catalogMsg"></span>
        </div>
        <div class="row" style="margin-top:16px"><button class="btn" id="saveSettings">Save settings</button><span class="count" id="setMsg"></span></div>
      </div>
      <div class="card">
        <div class="h2">Chain profiles</div>
        <div class="sub">Name a chain and call it as <code>xree/&lt;name&gt;</code> (or just the bare name) from any OpenAI-compatible client. One profile per block: a name line, then its models, one per line. Blank line between profiles.</div>
        <textarea id="profilesBox" class="mono" rows="8" spellcheck="false" placeholder="fast&#10;groq:llama-3.3-70b-versatile&#10;deepseek-4.1-flash&#10;&#10;deep&#10;openrouter:deepseek/deepseek-chat&#10;glm-5.3-flash"></textarea>
      </div>
      <div class="card">
        <div class="h2">LAN clients</div>
        <div class="sub">Share this instance on your network with per-client bearer tokens. Each key has its own daily request cap. Requires <b>Listen host</b> set to <code>0.0.0.0</code> on the Server tab.</div>
        <div class="row" style="gap:8px;flex-wrap:wrap;align-items:flex-end">
          <label style="flex:1;min-width:140px">Label <input type="text" id="ckLabel" placeholder="phone, laptop, codex"></label>
          <label style="width:130px">Daily cap <input type="number" id="ckCap" min="0" step="1" value="0" placeholder="0 = off"></label>
          <button class="btn sm" id="ckGen">Generate key</button>
        </div>
        <div style="overflow-x:auto;margin-top:14px">
          <table class="usg-log">
            <thead><tr><th>Label</th><th>Key</th><th>Daily cap</th><th>Used today</th><th></th></tr></thead>
            <tbody id="ckList"></tbody>
          </table>
        </div>
        <div class="count" id="ckMsg" style="margin-top:8px"></div>
      </div>
      <div class="card">
        <div class="h2">Provider quotas</div>
        <div class="sub">Leave a field at 0 for unlimited. Counted per provider for today and this calendar month (UTC). A provider that reaches a cap is skipped by the chain until the period rolls over, so a free tier never turns into a wall of 429s.</div>
        <div class="quota-grid" id="quotaList"></div>
        <div class="row" style="margin-top:14px"><button class="btn ghost sm" id="quotaSave">Save quotas</button><span class="count" id="quotaMsg"></span></div>
      </div>
      <div class="card">
        <div class="h2">Storage</div>
        <div class="sub" style="margin:0">Config and keys are stored locally at <code id="dataPath"></code></div>
      </div>
    </div></div>
  </section>
</main>
<div id="toasts"></div>

<script>
"use strict";
const $ = s => document.querySelector(s);
const $$ = s => Array.from(document.querySelectorAll(s));
const esc = s => String(s).replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));

const S = {
  state: null,
  chat: [],
  streaming: false,
  abort: null,
  mode: localStorage.getItem('xree.mode') || 'chain',
  modelByProvider: {},
  snippet: 'openai',
  client: 'claude'
};

function toast(msg, kind) {
  const el = document.createElement('div');
  el.className = 'toast ' + (kind || '');
  el.textContent = msg;
  $('#toasts').appendChild(el);
  setTimeout(() => { el.style.opacity = '0'; el.style.transition = '.3s'; setTimeout(() => el.remove(), 320); }, 3800);
}

function md(src) {
  if (!src) return '';
  let s = esc(src);
  const blocks = [];
  s = s.replace(/```(\w*)\n?([\s\S]*?)```/g, (m, lang, code) => {
    blocks.push('<pre><code>' + code.replace(/`/g, '&#96;') + '</code></pre>');
    return '\u0000' + (blocks.length - 1) + '\u0000';
  });
  s = s.replace(/`([^`\n]+)`/g, '<code>$1</code>');
  s = s.replace(/\*\*([^*\n]+)\*\*/g, '<strong>$1</strong>');
  s = s.replace(/(^|[^*])\*([^*\n]+)\*/g, '$1<em>$2</em>');
  s = s.replace(/^### (.*)$/gm, '<h3>$1</h3>');
  s = s.replace(/^## (.*)$/gm, '<h2>$1</h2>');
  s = s.replace(/^# (.*)$/gm, '<h1>$1</h1>');
  s = s.replace(/^&gt; (.*)$/gm, '<blockquote>$1</blockquote>');
  s = s.replace(/\[([^\]]+)\]\((https?:[^)\s]+)\)/g, '<a href="$2" target="_blank" rel="noopener">$1</a>');
  s = s.replace(/\n{2,}/g, '<br><br>').replace(/\n/g, '<br>');
  s = s.replace(/\u0000(\d+)\u0000/g, (m, i) => blocks[+i]);
  return s;
}

/* ---------------- state ---------------- */
async function loadState() {
  const r = await fetch('/api/state');
  S.state = await r.json();
  const st = S.state.settings;
  $('#verChip').textContent = 'v' + S.state.version;
  $('#dataPath').textContent = S.state.dataDir + '\\config.json';

  $('#temp').value = st.temperature; $('#tempVal').textContent = (+st.temperature).toFixed(2);
  $('#maxTok').value = st.maxTokens;
  $('#webToggle').checked = st.webSearch;
  $('#setTemp').value = st.temperature;
  $('#setMaxTok').value = st.maxTokens;
  $('#setTimeout').value = st.requestTimeoutMs;
  $('#setSystem').value = st.systemPrompt || '';
  $('#setWeb').checked = st.webSearch;
  $('#setVision').checked = st.visionFallback !== false;
  $('#setLogin').checked = !!st.runAtLogin;
  $('#setAutoUpdate').checked = st.autoUpdate !== false;
  $('#setCatalog').checked = st.catalogFeed !== false;
  $('#setCache').checked = !!st.responseCache;
  $('#setSem').checked = !!st.semanticCache;
  $('#setToolShim').checked = st.toolShim !== false;
  $('#setCtx').checked = st.contextReroute !== false;
  $('#setReqLog').checked = st.requestLog !== false;
  $('#setSemThresh').value = st.semanticThreshold != null ? st.semanticThreshold : 0.92;
  $('#setBudget').value = st.dailyTokenBudget || 0;
  $('#profilesBox').value = profilesToText(st.profiles || {});
  renderCatalogStatus();
  renderQuotas();
  renderUpdate();
  $('#srvPort').value = st.apiPort;
  $('#srvHost').value = st.apiHost || '127.0.0.1';
  $('#srvToken').value = st.apiToken || '';
  $('#srvAuto').checked = !!st.autoStartServer;
  $('#chainBox').value = (st.chain || []).join('\n');
  renderChainPreview();
  renderChainList();
  renderProviders();
  renderProviderSelect();
  renderSearchSelect();
  renderServer();
  applyMode(S.mode);
  restoreChat();
  refreshModels();
  try { localStorage.setItem('xree.chain', JSON.stringify(st.chain || [])); } catch (e) {}
  const h = (location.hash || '').replace('#', '');
  if (['chat', 'manage', 'server', 'usage', 'settings'].includes(h)) activateTab(h);
}

function renderUpdate() {
  const u = S.state && S.state.update;
  const bar = $('#updateBar');
  if (!u) { bar.classList.add('hidden'); return; }
  $('#updateText').textContent = 'XreeAI ' + u.latest + ' is available — you are on v' + S.state.version + '.';
  $('#updateLink').href = u.url;
  bar.classList.remove('hidden');
}

/* ---------------- chat ---------------- */
function applyMode(mode) {
  S.mode = mode;
  localStorage.setItem('xree.mode', mode);
  $$('#modeSeg button').forEach(b => b.classList.toggle('active', b.dataset.mode === mode));
  const direct = mode === 'direct';
  $('#directBox').style.opacity = direct ? '1' : '.4';
  $('#directBox').style.pointerEvents = direct ? 'auto' : 'none';
  $('#modelBox').style.opacity = direct ? '1' : '.4';
  $('#modelBox').style.pointerEvents = direct ? 'auto' : 'none';
  refreshModels();
}

function renderChainPreview() {
  const chain = ($('#chainBox').value || '').split('\n').map(s => s.trim()).filter(Boolean);
  const el = $('#chainPreview');
  if (!chain.length) {
    el.innerHTML = '<b>chain empty</b><br>Using the selected provider/model directly. Add models in Settings.';
  } else {
    el.innerHTML = '<b>chain ' + chain.length + '</b><br>' + chain.map((c, i) => (i ? '&#8594; ' : '') + esc(c)).join('<br>');
  }
}

function renderProviderSelect() {
  const sel = $('#providerSel');
  const keep = sel.value;
  const chats = S.state.providers.filter(p => (p.kind === 'chat' || p.kind === 'horde') && p.enabled);
  sel.innerHTML = '';
  if (!chats.length) {
    const o = document.createElement('option');
    o.value = ''; o.textContent = 'no provider enabled';
    sel.appendChild(o);
    return;
  }
  for (const p of chats) {
    const o = document.createElement('option');
    o.value = p.id; o.textContent = p.name;
    sel.appendChild(o);
  }
  const last = keep || S.state.settings.lastProvider;
  if (last && chats.some(p => p.id === last)) sel.value = last;
  const lastModel = S.state.settings.lastModel;
  if (lastModel) $('#modelInput').value = lastModel;
}

async function refreshModels() {
  const dl = $('#modelList');
  if (!S.state) return;
  let url = '/api/models?provider=all';
  if (S.mode === 'direct') {
    const p = $('#providerSel').value;
    if (!p) { dl.innerHTML = ''; return; }
    url = '/api/models?provider=' + encodeURIComponent(p);
  }
  try {
    const r = await fetch(url);
    const j = await r.json();
    const models = j.models || [];
    S.modelByProvider[url] = models;
    dl.innerHTML = '';
    const seen = new Set();
    for (const m of models) {
      const id = typeof m === 'string' ? m : m.id;
      if (!id || seen.has(id)) continue;
      seen.add(id);
      const o = document.createElement('option');
      o.value = id;
      dl.appendChild(o);
    }
  } catch (e) { /* keep previous */ }
}

function msgEl(msg) {
  const el = document.createElement('div');
  el.className = 'msg ' + msg.role;
  el.innerHTML =
    '<div class="avatar">' + (msg.role === 'user' ? 'YOU' : 'X') + '</div>' +
    '<div class="body">' +
      '<div class="who">' + (msg.role === 'user' ? 'You' : 'XreeAI') +
        '<span class="stat"></span><span class="route hidden"></span>' +
      '</div>' +
      '<div class="content"></div>' +
      '<div class="trace hidden"></div>' +
      '<div class="tools"></div>' +
      '<div class="msg-tools"></div>' +
    '</div>';
  return el;
}

function paintMsg(el, msg) {
  const content = el.querySelector('.content');
  const tools = el.querySelector('.tools');
  if (msg.role === 'user') {
    content.innerHTML = md(msg.content);
    return;
  }
  if (!msg.content) {
    content.innerHTML = '<div class="typing"><i></i><i></i><i></i></div>';
  } else {
    content.innerHTML = md(msg.content);
  }
  const route = el.querySelector('.route');
  if (msg.route) {
    route.classList.remove('hidden');
    route.textContent = msg.route;
  }
  const stat = el.querySelector('.stat');
  if (msg.meta && msg.meta.chars) stat.textContent = msg.meta.chars + ' chars';
  const trace = el.querySelector('.trace');
  if (msg.trace && msg.trace.length) {
    trace.classList.remove('hidden');
    trace.innerHTML = msg.trace.map(t => '<span class="' + (t.ok ? 'ok' : 'failed') + '">' + esc(t.text) + '</span>').join('');
  }
  if (msg.sources && msg.sources.length) {
    const box = document.createElement('div');
    box.className = 'searchbox';
    box.innerHTML = '<div class="st">web sources</div>' +
      msg.sources.map((r, i) => '<a href="' + esc(r.url) + '" target="_blank" rel="noopener">[' + (i + 1) + '] ' + esc(r.title) + '</a>').join('');
    const old = el.querySelector('.searchbox');
    if (old) old.remove();
    el.querySelector('.body').insertBefore(box, el.querySelector('.msg-tools'));
  }
  const mt = el.querySelector('.msg-tools');
  if (mt && !mt.dataset.init) {
    mt.dataset.init = '1';
    mt.innerHTML = '<button data-act="copy">copy</button>' +
      '<button data-act="speak">speak</button>' +
      '<button data-act="retry">retry</button>';
  }
}

function addMsgEl(msg) {
  const el = msgEl(msg);
  el._msg = msg;
  paintMsg(el, msg);
  $('#messages').appendChild(el);
  scrollDown(true);
  return el;
}

function scrollDown(force) {
  const m = $('#messages');
  const near = m.scrollHeight - m.scrollTop - m.clientHeight < 140;
  if (force || near) m.scrollTop = m.scrollHeight;
}

let renderQueued = false;
function queuePaint(el, msg) {
  if (renderQueued) return;
  renderQueued = true;
  setTimeout(() => { renderQueued = false; paintMsg(el, msg); scrollDown(false); }, 70);
}

function restoreChat() {
  try {
    const saved = JSON.parse(localStorage.getItem('xree.chat') || '[]');
    if (Array.isArray(saved) && saved.length) {
      S.chat = saved;
      $('#messages').innerHTML = '';
      for (const m of S.chat) addMsgEl(m);
    } else {
      welcome();
    }
  } catch (e) { welcome(); }
}

function saveChat() {
  try { localStorage.setItem('xree.chat', JSON.stringify(S.chat.slice(-60))); } catch (e) {}
}

function welcome() {
  const el = document.createElement('div');
  el.className = 'msg assistant';
  el.innerHTML = '<div class="avatar">X</div><div class="body"><div class="who">XreeAI</div>' +
    '<div class="content"><p>Ready. Pick a provider in <b>Manage</b>, set a fallback chain in <b>Settings</b>, then talk — XreeAI routes each request through the chain until one answers.</p>' +
    '<p style="color:var(--dim);font-size:13px">Chain mode tries your models in order across every enabled provider. Direct mode pins one provider and model.</p></div></div>';
  $('#messages').appendChild(el);
}

async function send() {
  if (S.streaming) return;
  const input = $('#input');
  const text = input.value.trim();
  if (!text) return;
  input.value = ''; input.style.height = 'auto';
  const userMsg = { role: 'user', content: text };
  S.chat.push(userMsg);
  addMsgEl(userMsg);

  const asst = { role: 'assistant', content: '', route: null, trace: [], sources: null, meta: {} };
  S.chat.push(asst);
  const el = addMsgEl(asst);

  S.streaming = true;
  S.abort = new AbortController();
  $('#sendBtn').disabled = true;
  $('#stopBtn').classList.remove('hidden');

  const body = {
    messages: S.chat.slice(0, -1).map(m => ({ role: m.role, content: m.content })),
    provider: $('#providerSel').value,
    model: $('#modelInput').value.trim(),
    chainMode: S.mode === 'chain',
    temperature: +$('#temp').value,
    maxTokens: +$('#maxTok').value,
    webSearch: $('#webToggle').checked
  };

  try {
    const res = await fetch('/api/chat', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body),
      signal: S.abort.signal
    });
    if (!res.ok || !res.body) {
      asst.content = 'Request failed (HTTP ' + res.status + ').';
      paintMsg(el, asst);
    } else {
      const reader = res.body.getReader();
      const dec = new TextDecoder();
      let buf = '';
      for (;;) {
        const { done, value } = await reader.read();
        if (done) break;
        buf += dec.decode(value, { stream: true });
        let idx;
        while ((idx = buf.indexOf('\n\n')) >= 0) {
          const chunk = buf.slice(0, idx);
          buf = buf.slice(idx + 2);
          for (const line of chunk.split('\n')) {
            if (!line.startsWith('data:')) continue;
            let ev;
            try { ev = JSON.parse(line.slice(5)); } catch (e) { continue; }
            onChatEvent(ev, asst, el);
          }
        }
      }
    }
  } catch (e) {
    if (e.name !== 'AbortError') {
      asst.content = (asst.content ? asst.content + '\n\n' : '') + '_connection error: ' + e.message + '_';
      paintMsg(el, asst);
    }
  } finally {
    S.streaming = false;
    S.abort = null;
    $('#sendBtn').disabled = false;
    $('#stopBtn').classList.add('hidden');
    if (!asst.content) { asst.content = '_stopped._'; }
    paintMsg(el, asst);
    scrollDown(false);
    saveChat();
  }
}

function onChatEvent(ev, asst, el) {
  if (ev.type === 'attempt') {
    if (!asst.trace) asst.trace = [];
    asst.trace.push({ ok: true, text: 'trying ' + ev.provider + ' / ' + (ev.model || 'auto') + '  (' + ev.attempt + '/' + ev.total + ')' });
    paintMsg(el, asst);
  } else if (ev.type === 'route') {
    asst.route = ev.provider + (ev.model ? ' · ' + ev.model : '');
    paintMsg(el, asst);
  } else if (ev.type === 'token') {
    asst.content += ev.v;
    queuePaint(el, asst);
  } else if (ev.type === 'fail') {
    if (!asst.trace) asst.trace = [];
    asst.trace.push({ ok: false, text: 'failed ' + ev.provider + (ev.model ? ' / ' + ev.model : '') + ' — ' + (ev.error || 'error') });
    paintMsg(el, asst);
  } else if (ev.type === 'search') {
    if (ev.results) { asst.sources = ev.results; paintMsg(el, asst); }
    else if (ev.error) { asst.trace = asst.trace || []; asst.trace.push({ ok: false, text: 'search: ' + ev.error }); paintMsg(el, asst); }
  } else if (ev.type === 'done') {
    asst.meta = { chars: ev.chars };
    if (ev.provider) asst.route = ev.provider + (ev.model ? ' · ' + ev.model : '');
    paintMsg(el, asst);
  } else if (ev.type === 'error') {
    if (!asst.trace) asst.trace = [];
    asst.trace.push({ ok: false, text: ev.message });
    asst.content = asst.content || '_No route completed._';
    paintMsg(el, asst);
  }
}

$('#sendBtn').addEventListener('click', send);
$('#stopBtn').addEventListener('click', () => { if (S.abort) S.abort.abort(); });
$('#input').addEventListener('keydown', e => {
  if (e.key === 'Enter' && !e.shiftKey) { e.preventDefault(); send(); }
});
$('#input').addEventListener('input', function () {
  this.style.height = 'auto';
  this.style.height = Math.min(this.scrollHeight, 220) + 'px';
});
$('#newChat').addEventListener('click', () => {
  S.chat = [];
  $('#messages').innerHTML = '';
  welcome();
  saveChat();
});
$('#temp').addEventListener('input', e => { $('#tempVal').textContent = (+e.target.value).toFixed(2); });
$$('#modeSeg button').forEach(b => b.addEventListener('click', () => applyMode(b.dataset.mode)));
$('#providerSel').addEventListener('change', refreshModels);
$('#refreshModels').addEventListener('click', () => { refreshModels(); toast('Model list refreshed', 'ok'); });

$('#messages').addEventListener('click', async e => {
  const btn = e.target.closest('.msg-tools button');
  if (!btn) return;
  const msgElx = btn.closest('.msg');
  const msg = msgElx._msg;
  if (!msg) return;
  const idx = S.chat.indexOf(msg);
  if (btn.dataset.act === 'copy') {
    try { await navigator.clipboard.writeText(msg.content); toast('Copied', 'ok'); } catch (e) { toast('Copy failed', 'bad'); }
  } else if (btn.dataset.act === 'speak') {
    btn.disabled = true; btn.textContent = 'speech...';
    try {
      const r = await fetch('/api/tts', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ text: msg.content }) });
      const ct = r.headers.get('content-type') || '';
      if (ct.includes('audio')) {
        const blob = await r.blob();
        new Audio(URL.createObjectURL(blob)).play();
      } else {
        const j = await r.json();
        toast(j.error || 'TTS unavailable', 'bad');
      }
    } catch (e) { toast('TTS failed', 'bad'); }
    btn.disabled = false; btn.textContent = 'speak';
  } else if (btn.dataset.act === 'retry') {
    const prevUser = [...S.chat].slice(0, idx).reverse().find(m => m.role === 'user');
    if (prevUser) { $('#input').value = prevUser.content; send(); }
  }
});

/* ---------------- manage ---------------- */
function healthLabel(h) {
  if (!h) return '';
  const total = (h.ok || 0) + (h.fail || 0);
  if (!total) return '';
  const parts = [h.ok + ' ok', h.fail + ' fail'];
  if (h.emaMs) parts.push(Math.round(h.emaMs) + 'ms');
  let cls = h.consecFail >= 3 ? 'bad' : (h.consecFail > 0 ? '' : 'ok');
  let title = (h.lastError || '') ;
  return '<span class="health ' + cls + '" title="' + esc(title) + '">' + parts.join(' · ') + '</span>';
}

function renderProviders() {
  const list = $('#provList');
  const q = $('#provFilter').value.trim().toLowerCase();
  const filters = new Set($$('#provFilters .fchip.on').map(b => b.dataset.f));
  const noCard = filters.has('nocard');
  list.innerHTML = '';
  let shown = 0, enabled = 0;
  for (const p of S.state.providers) {
    if (p.enabled) enabled++;
    if (filters.has('enabled') && !p.enabled) continue;
    if (filters.has('added') && !p.keySet) continue;
    if (noCard && /card/i.test(p.note || '')) continue;
    if (q && !(p.name.toLowerCase().includes(q) || p.id.toLowerCase().includes(q))) continue;
    shown++;
    const card = document.createElement('div');
    card.className = 'prov' + (p.enabled ? ' enabled' : '');
    card.dataset.id = p.id;
    const hasTpl = (p.base || '').includes('{account_id}');
    card.innerHTML =
      '<div class="prov-head">' +
        '<span class="pdot"></span>' +
        '<span class="pname">' + esc(p.name) + ' <span class="pid">' + esc(p.id) + '</span></span>' +
        '<span class="badge ' + esc(p.kind) + '">' + esc(p.kind) + '</span>' +
        (p.custom ? '<button class="del-prov" title="Remove custom provider">&times;</button>' : '') +
        '<label class="switch"><input type="checkbox" class="en"' + (p.enabled ? ' checked' : '') + '><span class="tr"></span></label>' +
      '</div>' +
      '<div class="prow">' +
        '<input class="pkey" type="password" autocomplete="new-password" placeholder="' + (p.keySet ? 'key saved (' + esc(p.keyHint) + ')' : 'API key') + '">' +
        '<button class="eye">show</button>' + (p.keySet ? '<button class="clear-key">clear</button>' : '') +
      '</div>' +
      '<div class="prow"><input class="pmore mono" spellcheck="false" placeholder="' +
        (p.keyCount > 1 ? (p.keyCount - 1) + ' extra keys saved — paste replacements to rotate on 429' : 'extra keys — comma or newline separated, rotated on rate limit') + '"></div>' +
      '<div class="prow"><input class="pbase mono" spellcheck="false" placeholder="' + esc(p.base || 'base url — endpoint not preset') + '" value="' + esc(p.baseOverride || '') + '"></div>' +
      (hasTpl ? '<div class="prow"><input class="pextra" spellcheck="false" placeholder="Cloudflare account ID" value="' + esc(p.extra || '') + '"></div>' : '') +
      '<div class="pfoot"><button class="test">Test</button><span class="ptest"></span>' +
        (p.keyCount > 1 ? '<span class="count">' + p.keyCount + ' keys</span>' : '') +
        (p.cooldownMs > 0 ? '<span class="count qpaused">cooling ' + Math.ceil(p.cooldownMs / 1000) + 's</span>' : '') +
        healthLabel(p.health) +
        (p.keysUrl ? '<a class="pkeys" href="' + esc(p.keysUrl) + '" target="_blank" rel="noopener">get key</a>' : '') +
      '</div>' +
      (p.note ? '<div class="note">' + esc(p.note) + '</div>' : '');
    list.appendChild(card);
  }
  $('#provCount').textContent = shown + ' / ' + S.state.providers.length + ' providers · ' + enabled + ' enabled';
}

async function saveProvider(id, patch) {
  const r = await fetch('/api/provider', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(Object.assign({ id }, patch)) });
  const j = await r.json();
  if (!j.ok) toast(j.error || 'save failed', 'bad');
  return j;
}

$('#provList').addEventListener('change', async e => {
  const card = e.target.closest('.prov');
  if (!card) return;
  const id = card.dataset.id;
  if (e.target.classList.contains('en')) {
    await saveProvider(id, { enabled: e.target.checked });
    await loadState();
  } else if (e.target.classList.contains('pkey')) {
    const v = e.target.value.trim();
    if (v) {
      await saveProvider(id, { key: v });
      toast('key saved · ' + id, 'ok');
      e.target.value = '';
      await loadState();
    }
  } else if (e.target.classList.contains('pmore')) {
    const v = e.target.value.trim();
    if (v) {
      const keys = v.split(/[\n,;]+/).map(s => s.trim()).filter(Boolean);
      await saveProvider(id, { keys });
      toast(keys.length + ' extra keys saved · ' + id, 'ok');
      e.target.value = '';
      await loadState();
    }
  } else if (e.target.classList.contains('pbase')) {
    await saveProvider(id, { base: e.target.value.trim() });
    toast('base url updated · ' + id, 'ok');
  } else if (e.target.classList.contains('pextra')) {
    await saveProvider(id, { extra: e.target.value.trim() });
    toast('account id saved · ' + id, 'ok');
  }
});
$('#provList').addEventListener('click', async e => {
  const card = e.target.closest('.prov');
  if (!card) return;
  const id = card.dataset.id;
  if (e.target.classList.contains('del-prov')) {
    if (!confirm('Remove custom provider "' + id + '"?')) return;
    const r = await fetch('/api/provider/remove', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ id }) });
    const j = await r.json();
    if (j.ok) { toast('removed · ' + id); await loadState(); }
    else toast(j.error || 'remove failed', 'bad');
  } else if (e.target.classList.contains('eye')) {
    const inp = card.querySelector('.pkey');
    inp.type = inp.type === 'password' ? 'text' : 'password';
    e.target.textContent = inp.type === 'password' ? 'show' : 'hide';
  } else if (e.target.classList.contains('clear-key')) {
    await saveProvider(id, { key: '' });
    toast('key cleared · ' + id);
    await loadState();
  } else if (e.target.classList.contains('test')) {
    const out = card.querySelector('.ptest');
    out.className = 'ptest'; out.textContent = 'testing…';
    const btn = e.target; btn.disabled = true;
    try {
      const r = await fetch('/api/provider/test', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ id }) });
      const j = await r.json();
      if (j.ok) {
        out.className = 'ptest ok';
        out.textContent = j.models ? (j.models + ' models · ' + (j.sample || []).slice(0, 3).join(', ')) : (j.note || 'ok');
      } else {
        out.className = 'ptest bad';
        out.textContent = j.error || 'failed';
      }
    } catch (err) {
      out.className = 'ptest bad'; out.textContent = 'request failed';
    }
    btn.disabled = false;
  }
});
$('#provFilter').addEventListener('input', renderProviders);
$$('#provFilters .fchip').forEach(b => b.addEventListener('click', () => { b.classList.toggle('on'); renderProviders(); }));

/* ---- key export / import ---- */
$('#keysExport').addEventListener('click', async () => {
  try {
    const r = await fetch('/api/keys/export');
    const text = await r.text();
    const stamp = new Date().toISOString().slice(0, 19).replace(/[:T]/g, '-');
    const url = URL.createObjectURL(new Blob([text], { type: 'application/json' }));
    const a = document.createElement('a');
    a.href = url; a.download = 'xreeai-keys-' + stamp + '.json';
    document.body.appendChild(a); a.click(); a.remove();
    URL.revokeObjectURL(url);
    toast('keys exported', 'ok');
  } catch (err) { toast('export failed', 'bad'); }
});
$('#keysImport').addEventListener('click', () => $('#keysFile').click());
$('#keysFile').addEventListener('change', async e => {
  const file = e.target.files[0];
  e.target.value = '';
  if (!file) return;
  try {
    const text = await file.text();
    const r = await fetch('/api/keys/import', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: text });
    const j = await r.json();
    if (j.ok) {
      toast('imported ' + j.imported + ' · skipped ' + j.skipped, j.imported ? 'ok' : 'bad');
      await loadState();
    } else toast(j.error || 'import failed', 'bad');
  } catch (err) { toast('import failed', 'bad'); }
});

/* ---- custom providers ---- */
$('#customAdd').addEventListener('click', () => {
  const f = $('#customForm');
  f.classList.toggle('hidden');
  if (!f.classList.contains('hidden')) $('#cfName').focus();
});
$('#cfCancel').addEventListener('click', () => $('#customForm').classList.add('hidden'));
$('#cfSave').addEventListener('click', async () => {
  const name = $('#cfName').value.trim();
  const base = $('#cfBase').value.trim();
  const api = $('#cfApi').value;
  const key = $('#cfKey').value.trim();
  const msg = $('#cfMsg');
  if (!name || !base) { msg.textContent = 'name and base url are required'; return; }
  msg.textContent = 'adding…';
  try {
    const r = await fetch('/api/provider/custom', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ name, base, api, key }) });
    const j = await r.json();
    if (j.ok) {
      toast('provider added · ' + name, 'ok');
      $('#cfName').value = ''; $('#cfBase').value = ''; $('#cfKey').value = '';
      msg.textContent = '';
      $('#customForm').classList.add('hidden');
      await loadState();
    } else { msg.textContent = j.error || 'add failed'; }
  } catch (err) { msg.textContent = 'add failed'; }
});

/* ---------------- settings ---------------- */
function renderSearchSelect() {
  const sel = $('#setSearchProv');
  sel.innerHTML = '<option value="">auto (first configured)</option>';
  for (const p of S.state.providers) {
    if (p.kind !== 'search') continue;
    const o = document.createElement('option');
    o.value = p.id; o.textContent = p.name + (p.keySet || p.keyless ? '' : ' — no key');
    sel.appendChild(o);
  }
  sel.value = S.state.settings.searchProvider || '';
}

function chainItems() {
  return ($('#chainBox').value || '').split('\n').map(s => s.trim()).filter(Boolean);
}

function writeChainItems(items) {
  $('#chainBox').value = items.join('\n');
  renderChainPreview();
  renderChainList();
}

let chainDragIdx = null;
function renderChainList() {
  const box = $('#chainList');
  if (!box) return;
  const items = chainItems();
  if (!items.length) {
    box.innerHTML = '<div class="note" style="padding:6px 0">No chain entries yet — add one model per line above.</div>';
    return;
  }
  box.innerHTML = '';
  items.forEach((it, i) => {
    const row = document.createElement('div');
    row.draggable = true;
    row.dataset.idx = i;
    row.style.cssText = 'display:flex;align-items:center;gap:8px;padding:6px 8px;border:1px solid var(--line);border-radius:6px;margin-top:6px;background:var(--panel);cursor:grab';
    row.innerHTML = '<span style="color:var(--dim2);font-size:11px;min-width:14px">' + (i + 1) + '</span>' +
      '<code style="flex:1;font-size:12px;overflow:hidden;text-overflow:ellipsis">' + esc(it) + '</code>' +
      '<button class="btn ghost sm" data-up="' + i + '" title="Move up">&#8593;</button>' +
      '<button class="btn ghost sm" data-down="' + i + '" title="Move down">&#8595;</button>' +
      '<button class="btn ghost sm" data-del="' + i + '" title="Remove">&#215;</button>';
    row.addEventListener('dragstart', () => { chainDragIdx = i; row.style.opacity = '.4'; });
    row.addEventListener('dragend', () => { row.style.opacity = '1'; });
    row.addEventListener('dragover', e => e.preventDefault());
    row.addEventListener('drop', e => {
      e.preventDefault();
      if (chainDragIdx === null || chainDragIdx === i) return;
      const arr = chainItems();
      const moved = arr.splice(chainDragIdx, 1)[0];
      arr.splice(i, 0, moved);
      chainDragIdx = null;
      writeChainItems(arr);
    });
    box.appendChild(row);
  });
}

$('#chainList').addEventListener('click', e => {
  const b = e.target.closest('button');
  if (!b) return;
  const arr = chainItems();
  if (b.dataset.up !== undefined) {
    const i = +b.dataset.up;
    if (i > 0) { const t = arr[i - 1]; arr[i - 1] = arr[i]; arr[i] = t; writeChainItems(arr); }
  } else if (b.dataset.down !== undefined) {
    const i = +b.dataset.down;
    if (i < arr.length - 1) { const t = arr[i + 1]; arr[i + 1] = arr[i]; arr[i] = t; writeChainItems(arr); }
  } else if (b.dataset.del !== undefined) {
    arr.splice(+b.dataset.del, 1);
    writeChainItems(arr);
  }
});

$('#chainBox').addEventListener('input', () => { renderChainPreview(); renderChainList(); });

function renderCatalogStatus() {
  const c = (S.state && S.state.catalog) || {};
  let txt = (c.count || 0) + ' providers';
  if (c.updated) txt += ' · feed ' + c.updated;
  if (c.error) txt += ' · ' + c.error;
  $('#catalogMsg').textContent = txt;
  $('#catalogMsg').className = 'count' + (c.error ? ' qpaused' : '');
}

$('#catalogRefresh').addEventListener('click', async () => {
  $('#catalogMsg').textContent = 'refreshing…';
  try {
    const j = await (await fetch('/api/catalog/refresh', { method: 'POST' })).json();
    if (j.ok) toast('catalog refreshed · ' + j.catalog.count + ' providers', 'ok');
    else toast(j.error || 'catalog refresh failed', 'bad');
  } catch (e) { toast('catalog refresh failed', 'bad'); }
  await refreshState();
  renderCatalogStatus();
});

function profilesToText(profiles) {
  const names = Object.keys(profiles || {});
  return names.map(n => n + '\n' + (profiles[n] || []).join('\n')).join('\n\n');
}
function textToProfiles(text) {
  const out = {};
  const blocks = (text || '').split(/\n\s*\n/);
  for (const b of blocks) {
    const lines = b.split('\n').map(s => s.trim()).filter(Boolean);
    if (lines.length < 1) continue;
    const name = lines[0];
    if (!name || name === '0' || /\s/.test(name)) continue;
    out[name] = lines.slice(1);
  }
  return out;
}
function etaText(sec) {
  if (sec == null || sec <= 0) return '';
  if (sec < 60) return '~' + sec + 's';
  if (sec < 3600) return '~' + Math.round(sec / 60) + 'm';
  return '~' + (sec / 3600).toFixed(1) + 'h';
}

function renderQuotas() {
  if (!S.state) return;
  const quotas = S.state.settings.quotas || {};
  const used = S.state.quotaUsed || {};
  const rows = S.state.providers.filter(p => {
    if (p.kind !== 'chat' && p.kind !== 'horde') return false;
    return p.enabled || quotas[p.id] || used[p.id];
  });
  if (!rows.length) {
    $('#quotaList').innerHTML = '<div class="note">Enable a provider first — quotas apply to enabled chat providers.</div>';
    return;
  }
  let html = '<div class="qhead qrow"><span>Provider</span><span>Per day: requests</span><span>Per day: tokens</span><span>Per month: requests</span><span>Per month: tokens</span><span>Today / month</span></div>';
  for (const p of rows) {
    const q = quotas[p.id] || {};
    const u = used[p.id] || {};
    const cell = (k, v) => '<input type="number" min="0" step="1" data-quota="' + esc(p.id) + '" data-k="' + k + '" value="' + (v || 0) + '">';
    const eta = [];
    if (u.dayReqEtaSec > 0) eta.push('req in ' + etaText(u.dayReqEtaSec));
    if (u.dayTokEtaSec > 0) eta.push('tok in ' + etaText(u.dayTokEtaSec));
    const pressure = u.pressure > 0.01 ? ' · load ' + Math.round(u.pressure * 100) + '%' : '';
    html += '<div class="qrow">' +
      '<span class="qname" title="' + esc(p.note || '') + '">' + esc(p.name) + '</span>' +
      cell('dailyReq', q.dailyReq) + cell('dailyTokens', q.dailyTokens) +
      cell('monthlyReq', q.monthlyReq) + cell('monthlyTokens', q.monthlyTokens) +
      '<span class="qused' + (u.blocked ? ' qpaused' : '') + '">' +
        (u.dayReq || 0) + '/' + (q.dailyReq || '&#8734;') + ' req · ' +
        (u.dayTokens || 0) + '/' + (q.dailyTokens || '&#8734;') + ' tok' +
        (u.blocked ? ' · paused' : '') +
        (eta.length ? ' · ' + eta.join(', ') : '') + pressure +
      '</span></div>';
  }
  $('#quotaList').innerHTML = '<div class="quota-wrap">' + html + '</div>';
}

$('#quotaSave').addEventListener('click', async () => {
  const quotas = {};
  $$('#quotaList input[data-quota]').forEach(inp => {
    const id = inp.dataset.quota, k = inp.dataset.k;
    const v = Math.max(0, Math.floor(+inp.value || 0));
    if (!quotas[id]) quotas[id] = { dailyReq: 0, dailyTokens: 0, monthlyReq: 0, monthlyTokens: 0 };
    quotas[id][k] = v;
  });
  for (const id of Object.keys(quotas)) {
    const q = quotas[id];
    if (!q.dailyReq && !q.dailyTokens && !q.monthlyReq && !q.monthlyTokens) delete quotas[id];
  }
  const r = await fetch('/api/config', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ quotas }) });
  const j = await r.json();
  if (j.ok) {
    S.state.settings = j.settings;
    renderQuotas();
    toast('quota caps saved', 'ok');
  } else toast('save failed', 'bad');
});

$('#saveSettings').addEventListener('click', async () => {
  const chain = $('#chainBox').value.split('\n').map(s => s.trim()).filter(Boolean);
  const body = {
    chain,
    temperature: +$('#setTemp').value,
    maxTokens: +$('#setMaxTok').value,
    requestTimeoutMs: +$('#setTimeout').value,
    systemPrompt: $('#setSystem').value,
    webSearch: $('#setWeb').checked,
    searchProvider: $('#setSearchProv').value,
    visionFallback: $('#setVision').checked,
    runAtLogin: $('#setLogin').checked,
    autoUpdate: $('#setAutoUpdate').checked,
    catalogFeed: $('#setCatalog').checked,
    responseCache: $('#setCache').checked,
    semanticCache: $('#setSem').checked,
    toolShim: $('#setToolShim').checked,
    contextReroute: $('#setCtx').checked,
    requestLog: $('#setReqLog').checked,
    semanticThreshold: Math.min(1, Math.max(0.5, +$('#setSemThresh').value || 0.92)),
    dailyTokenBudget: Math.max(0, Math.floor(+$('#setBudget').value || 0)),
    profiles: textToProfiles($('#profilesBox').value)
  };
  const r = await fetch('/api/config', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  const j = await r.json();
  if (j.ok) {
    toast('settings saved', 'ok');
    S.state.settings = j.settings;
    $('#temp').value = j.settings.temperature;
    $('#tempVal').textContent = (+j.settings.temperature).toFixed(2);
    $('#maxTok').value = j.settings.maxTokens;
    $('#webToggle').checked = j.settings.webSearch;
    renderChainPreview();
    refreshModels();
  } else toast('save failed', 'bad');
});

/* ---------------- client keys ---------------- */
async function renderClientKeys() {
  let j;
  try { j = await (await fetch('/api/clientkeys')).json(); } catch (e) { return; }
  const keys = j.keys || [];
  if (!keys.length) {
    $('#ckList').innerHTML = '<tr><td colspan="5" style="color:var(--dim2);padding:14px">No client keys yet.</td></tr>';
    return;
  }
  $('#ckList').innerHTML = keys.map(k =>
    '<tr>' +
      '<td>' + esc(k.label || 'client') + '</td>' +
      '<td><code>' + esc(k.key) + '</code></td>' +
      '<td>' + (k.dailyReq ? k.dailyReq : '&#8734;') + '</td>' +
      '<td>' + (k.used || 0) + (k.dailyReq ? ' / ' + k.dailyReq : '') + '</td>' +
      '<td><button class="btn ghost sm" data-revoke="' + esc(k.key) + '">Revoke</button></td>' +
      '</tr>').join('');
  $$('#ckList button[data-revoke]').forEach(b => b.addEventListener('click', async () => {
    await fetch('/api/clientkeys', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ action: 'revoke', key: b.dataset.revoke }) });
    toast('key revoked', 'ok');
    renderClientKeys();
  }));
}
$('#ckGen').addEventListener('click', async () => {
  const body = { action: 'generate', label: ($('#ckLabel').value || '').trim() || 'client', dailyReq: Math.max(0, Math.floor(+$('#ckCap').value || 0)) };
  const r = await fetch('/api/clientkeys', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  const j = await r.json();
  if (j.ok) {
    $('#ckMsg').textContent = 'new key: ' + j.key;
    try { await navigator.clipboard.writeText(j.key); $('#ckMsg').textContent = 'copied: ' + j.key; } catch (e) {}
    $('#ckLabel').value = ''; $('#ckCap').value = '0';
    toast('client key created', 'ok');
    renderClientKeys();
  } else toast(j.error || 'generate failed', 'bad');
});

/* ---------------- inspector ---------------- */
async function renderInspector() {
  let j;
  try { j = await (await fetch('/api/inspector')).json(); } catch (e) { return; }
  const rows = j.entries || [];
  if (!rows.length) {
    $('#inspList').innerHTML = '<tr><td colspan="6" style="color:var(--dim2);padding:14px">No upstream calls captured yet.</td></tr>';
    return;
  }
  const rowsHtml = rows.map(e => {
    const ok = e.status >= 200 && e.status < 300;
    let time = '—';
    try { time = new Date(e.ts).toLocaleTimeString(); } catch (err) {}
    return '<tr>' +
      '<td>' + esc(time) + '</td>' +
      '<td>' + esc(e.provider || '—') + '</td>' +
      '<td><code>' + esc(e.model || '—') + '</code></td>' +
      '<td class="' + (ok ? 'ok' : 'bad') + '">' + (e.status || '—') + '</td>' +
      '<td>' + (e.latencyMs ? e.latencyMs + ' ms' : '—') + '</td>' +
      '<td><button class="btn ghost sm" data-replay="' + esc(e.id) + '">Replay</button></td>' +
      '</tr>';
  }).join('');
  $('#inspList').innerHTML = rowsHtml;
  $$('#inspList button[data-replay]').forEach(b => b.addEventListener('click', async () => {
    const id = b.dataset.replay;
    b.textContent = '…';
    const r = await fetch('/api/inspector/replay', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ id }) });
    const jj = await r.json();
    b.textContent = 'Replay';
    if (jj.ok) toast('replay ok · ' + jj.status + ' · ' + jj.provider + ' ' + jj.model, 'ok');
    else toast('replay failed · ' + (jj.status || '—') + ' · ' + (jj.error || ''), 'bad');
  }));
}
$('#inspRefresh').addEventListener('click', renderInspector);

/* ---------------- server ---------------- */
function renderServer() {
  if (!S.state) return;
  const st = S.state.settings;
  const running = S.state.apiRunning;
  $('#srvPill').textContent = running ? 'running' : 'stopped';
  $('#srvPill').className = 'pill ' + (running ? 'on' : 'off');
  $('#srvToggle').textContent = running ? 'Stop server' : 'Start server';
  $('#srvToggle').className = 'btn' + (running ? ' danger' : '');
  $('#srvDot').className = 'dot' + (running ? ' on' : '');
  $('#srvChip').textContent = running ? 'API on :' + st.apiPort : 'Server off';
  const ep = $('#srvEndpoints');
  if (running) {
    const host = st.apiHost === '0.0.0.0' ? '127.0.0.1' : st.apiHost;
    const base = 'http://' + host + ':' + st.apiPort;
    ep.innerHTML =
      epRow('POST', base + '/v1/chat/completions') +
      epRow('GET', base + '/v1/models') +
      epRow('POST', base + '/v1/messages');
  } else {
    ep.innerHTML = '<div class="note">Start the server to expose OpenAI (<code>/v1/chat/completions</code>) and Anthropic (<code>/v1/messages</code>) compatible endpoints.</div>';
  }
  renderSnippet();
  if (typeof renderClient === 'function') renderClient();
}
function epRow(m, u) {
  return '<div class="endpoint"><span class="m">' + m + '</span><code>' + esc(u) + '</code><button class="copy" data-copy="' + esc(u) + '">copy</button></div>';
}
document.addEventListener('click', async e => {
  const c = e.target.closest('[data-copy]');
  if (!c) return;
  try { await navigator.clipboard.writeText(c.dataset.copy); toast('Copied', 'ok'); } catch (err) {}
});

$('#srvApply').addEventListener('click', async () => {
  const body = {
    apiPort: +$('#srvPort').value,
    apiHost: $('#srvHost').value,
    apiToken: $('#srvToken').value.trim(),
    autoStartServer: $('#srvAuto').checked
  };
  $('#srvMsg').textContent = 'applying…';
  const r = await fetch('/api/config', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  const j = await r.json();
  $('#srvMsg').textContent = j.serverRestarted ? 'restarted on new port' : 'applied';
  if (j.serverError) toast(j.serverError, 'bad');
  await refreshState();
});
$('#srvToggle').addEventListener('click', async () => {
  const running = S.state.apiRunning;
  $('#srvMsg').textContent = running ? 'stopping…' : 'starting…';
  const r = await fetch('/api/server', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ action: running ? 'stop' : 'start' }) });
  const j = await r.json();
  if (!j.ok) toast(j.error || 'server error', 'bad');
  $('#srvMsg').textContent = '';
  await refreshState();
});

async function refreshState() {
  const r = await fetch('/api/state');
  S.state = await r.json();
  renderServer();
  renderProviders();
  renderProviderSelect();
  renderSearchSelect();
  renderQuotas();
  renderCatalogStatus();
}

function renderSnippet() {
  const st = S.state.settings;
  const host = st.apiHost === '0.0.0.0' ? '127.0.0.1' : st.apiHost;
  const base = 'http://' + host + ':' + st.apiPort;
  const token = st.apiToken || 'xree-local';
  const snips = {
    openai: 'curl ' + base + '/v1/chat/completions \\\n' +
      '  -H "Content-Type: application/json" \\\n' +
      '  -H "Authorization: Bearer ' + token + '" \\\n' +
      '  -d \'{\n' +
      '    "model": "auto",\n' +
      '    "messages": [{"role": "user", "content": "Explain fallback routing in one paragraph."}],\n' +
      '    "stream": true\n' +
      '  }\'',
    python: 'from openai import OpenAI\n\n' +
      'client = OpenAI(\n' +
      '    base_url="' + base + '/v1",\n' +
      '    api_key="' + token + '",\n' +
      ')\n\n' +
      'resp = client.chat.completions.create(\n' +
      '    model="auto",  # or "groq:llama-3.3-70b-versatile"\n' +
      '    messages=[{"role": "user", "content": "hello"}],\n' +
      ')\n' +
      'print(resp.choices[0].message.content)',
    anthropic: 'from anthropic import Anthropic\n\n' +
      'client = Anthropic(\n' +
      '    base_url="' + base + '",\n' +
      '    api_key="' + token + '",\n' +
      ')\n\n' +
      'msg = client.messages.create(\n' +
      '    model="auto",\n' +
      '    max_tokens=1024,\n' +
      '    messages=[{"role": "user", "content": "hello"}],\n' +
      ')\n' +
      'print(msg.content[0].text)',
    js: 'const res = await fetch("' + base + '/v1/chat/completions", {\n' +
      '  method: "POST",\n' +
      '  headers: {\n' +
      '    "Content-Type": "application/json",\n' +
      '    "Authorization": "Bearer ' + token + '"\n' +
      '  },\n' +
      '  body: JSON.stringify({\n' +
      '    model: "auto",\n' +
      '    messages: [{ role: "user", content: "hello" }]\n' +
      '  })\n' +
      '});\n' +
      'const data = await res.json();\n' +
      'console.log(data.choices[0].message.content);'
  };
  $('#snippet').textContent = snips[S.snippet];
}
$('#snipTabs').addEventListener('click', e => {
  const b = e.target.closest('button[data-snip]');
  if (!b) return;
  S.snippet = b.dataset.snip;
  $$('#snipTabs button').forEach(x => x.classList.toggle('active', x === b));
  renderSnippet();
});
$('#srvPort').addEventListener('input', renderSnippet);
$('#srvToken').addEventListener('input', renderSnippet);
/* ---------------- one-click client setup ---------------- */
const CLIENT_DEFS = {
  claude: {
    file: 'claude-settings.json', lang: 'json',
    desc: 'Paste into ~/.claude/settings.json (create it if missing), then restart Claude Code. The env block overrides Anthropic for that user.',
    body: (base, token) => JSON.stringify({
      env: {
        ANTHROPIC_BASE_URL: base,
        ANTHROPIC_AUTH_TOKEN: token,
        ANTHROPIC_MODEL: 'auto'
      }
    }, null, 2)
  },
  qoder: {
    file: 'qoder-model.txt', lang: 'text',
    desc: 'In Qoder open Settings → Models → add a custom model, choose OpenAI-compatible, and paste these three fields.',
    body: (base, token) => 'Base URL:  ' + base + '/v1\nAPI key:   ' + token + '\nModel:     auto\n'
  },
  opencode: {
    file: 'opencode.json', lang: 'json',
    desc: 'Save as opencode.json in the project root (or ~/.config/opencode/opencode.json for every project), then restart OpenCode.',
    body: (base, token) => JSON.stringify({
      '$schema': 'https://opencode.ai/config.json',
      provider: {
        xreeai: {
          npm: '@ai-sdk/openai-compatible',
          name: 'XreeAI',
          options: { baseURL: base + '/v1', apiKey: token },
          models: { auto: { name: 'XreeAI auto' } }
        }
      },
      model: 'xreeai/auto'
    }, null, 2)
  },
  kilo: {
    file: 'vscode-settings.json', lang: 'json',
    desc: 'Merge into your VS Code settings.json (current user). In Kilo Code this selects the OpenAI-compatible provider.',
    body: (base, token) => JSON.stringify({
      'kilo-code.apiProvider': 'openai',
      'kilo-code.openAiBaseUrl': base + '/v1',
      'kilo-code.openAiApiKey': token,
      'kilo-code.openAiModelId': 'auto'
    }, null, 2)
  },
  cline: {
    file: 'vscode-settings.json', lang: 'json',
    desc: 'Merge into your VS Code settings.json (current user). In Cline this selects the OpenAI-compatible provider.',
    body: (base, token) => JSON.stringify({
      'cline.apiProvider': 'openai',
      'cline.openAiBaseUrl': base + '/v1',
      'cline.openAiApiKey': token,
      'cline.openAiModelId': 'auto'
    }, null, 2)
  },
  roo: {
    file: 'vscode-settings.json', lang: 'json',
    desc: 'Merge into your VS Code settings.json (current user). In Roo Code this selects the OpenAI-compatible provider.',
    body: (base, token) => JSON.stringify({
      'roo-cline.apiProvider': 'openai',
      'roo-cline.openAiBaseUrl': base + '/v1',
      'roo-cline.openAiApiKey': token,
      'roo-cline.openAiModelId': 'auto'
    }, null, 2)
  },
  pi: {
    file: 'pi-env.txt', lang: 'text',
    desc: 'Environment for any OpenAI-compatible CLI or agent (Pi, aider, llm, scripts). Set these before launching the tool.',
    body: (base, token) => 'OPENAI_BASE_URL=' + base + '/v1\nOPENAI_API_KEY=' + token + '\n'
  },
  codex: {
    file: 'config.toml', lang: 'toml',
    desc: 'Save as ~/.codex/config.toml. The wire API is the chat-completions endpoint; export XREEAI_API_KEY with the token before launching. Add XREEAI_BASE_URL to your shell if you move the port.',
    body: (base, token) => [
      'model = "auto"',
      'model_provider = "xreeai"',
      '',
      '[model_providers.xreeai]',
      'name = "XreeAI"',
      'base_url = "' + base + '/v1"',
      'env_key = "XREEAI_API_KEY"',
      'wire_api = "chat"',
      '',
      '# export XREEAI_API_KEY=' + token
    ].join('\n')
  },
  cursor: {
    file: 'cursor-openai.txt', lang: 'text',
    desc: 'Cursor Settings → Models → OpenAI API key, then enable the custom base URL override (Cursor → Settings → Network or the model settings panel depending on version).',
    body: (base, token) => 'OpenAI API key:  ' + token + '\nOverride base URL: ' + base + '/v1\nModel:            auto\n'
  },
  aider: {
    file: 'aider.conf.yml', lang: 'yaml',
    desc: 'Save as ~/.aider.conf.yml (global) or .aider.conf.yml in the project root. Then run aider normally.',
    body: (base, token) => ['openai-api-base: ' + base + '/v1', 'openai-api-key: ' + token, 'model: openai/auto'].join('\n') + '\n'
  },
  continue: {
    file: 'continue-config.yaml', lang: 'yaml',
    desc: 'Save as ~/.continue/config.yaml (Continue extension). Then pick "XreeAI auto" in the model dropdown.',
    body: (base, token) => [
      'name: xreeai',
      'version: 0.0.1',
      'schema: v1',
      'models:',
      '  - name: XreeAI auto',
      '    provider: openai',
      '    model: auto',
      '    apiBase: ' + base + '/v1',
      '    apiKey: ' + token
    ].join('\n') + '\n'
  },
  zed: {
    file: 'zed-settings.json', lang: 'json',
    desc: 'Merge into Zed settings.json (cmd-, → Open Settings). Set the OpenAI API key through Zed\'s assistant settings; the language_models block points Zed at XreeAI.',
    body: (base, token) => JSON.stringify({
      language_models: {
        openai: {
          api_url: base + '/v1',
          available_models: [{ name: 'auto', display_name: 'XreeAI auto', max_tokens: 8192 }]
        }
      }
    }, null, 2)
  },
  jetbrains: {
    file: 'jetbrains-ai.txt', lang: 'text',
    desc: 'JetBrains AI Assistant / Junie: Settings → Tools → AI Assistant → Models → OpenAI-compatible, then paste these fields. Newer builds accept a custom base URL under "Third-party providers".',
    body: (base, token) => 'Provider:   OpenAI-compatible\nBase URL:   ' + base + '/v1\nAPI key:    ' + token + '\nModel:      auto\n'
  }
};

function clientFields() {
  const st = S.state.settings;
  const host = st.apiHost === '0.0.0.0' ? '127.0.0.1' : st.apiHost;
  return {
    base: 'http://' + host + ':' + st.apiPort,
    token: st.apiToken || 'xree-local'
  };
}

function clientBody() {
  const d = CLIENT_DEFS[S.client];
  const f = clientFields();
  return d.body(f.base, f.token);
}

function renderClient() {
  const d = CLIENT_DEFS[S.client];
  const st = S.state.settings;
  let desc = d.desc;
  if (!st.apiToken) desc += ' No bearer token is set on the server, so any key value is accepted here.';
  $('#clientDesc').textContent = desc;
  $('#clientSnip').textContent = '// ' + d.file + '\n' + clientBody();
}

$('#clientTabs').addEventListener('click', e => {
  const b = e.target.closest('button[data-client]');
  if (!b) return;
  S.client = b.dataset.client;
  $$('#clientTabs button').forEach(x => x.classList.toggle('active', x === b));
  renderClient();
});
$('#clientCopy').addEventListener('click', async () => {
  try {
    await navigator.clipboard.writeText(clientBody());
    $('#clientMsg').textContent = 'copied';
    setTimeout(() => { $('#clientMsg').textContent = ''; }, 2000);
  } catch (e) { toast('copy blocked by the browser', 'bad'); }
});
$('#clientDownload').addEventListener('click', () => {
  const d = CLIENT_DEFS[S.client];
  const blob = new Blob([clientBody()], { type: 'application/json' });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = d.file;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 2000);
});
$('#srvPort').addEventListener('input', renderClient);
$('#srvToken').addEventListener('input', renderClient);

/* ---------------- usage ---------------- */
async function renderUsage() {
  let j;
  try { j = await (await fetch('/api/usage')).json(); } catch (e) { return; }
  const t = j.totals || {};
  const todayCount = Object.values(j.today || {}).reduce((a, b) => a + b, 0);
  const ms = v => v ? Math.round(v) + ' ms' : '—';
  const stats = [
    ['Requests', t.requests || 0],
    ['Failures', t.failures || 0],
    ['p50 latency', ms(t.p50Ms)],
    ['p95 latency', ms(t.p95Ms)],
    ['Avg TTFT', ms(t.avgTtftMs)],
    ['Today', todayCount]
  ];
  $('#usageStats').innerHTML = stats.map(([l, n]) =>
    '<div class="usg-stat"><div class="n">' + esc(String(n)) + '</div><div class="l">' + esc(l) + '</div></div>').join('');

  const byProv = {};
  for (const e of (j.events || [])) {
    const k = e.provider || '—';
    const b = byProv[k] || (byProv[k] = { n: 0, f: 0, lats: [], ttfts: [] });
    b.n++;
    if (!(e.status >= 200 && e.status < 300)) b.f++;
    if (e.latencyMs > 0) b.lats.push(e.latencyMs);
    if (e.ttftMs > 0) b.ttfts.push(e.ttftMs);
  }
  const pct = (arr, p) => {
    if (!arr.length) return 0;
    const s = arr.slice().sort((a, b) => a - b);
    return s[Math.floor(p * (s.length - 1))];
  };
  const provRows = Object.keys(byProv).sort((a, b) => byProv[b].n - byProv[a].n).map(k => {
    const b = byProv[k];
    const avgT = b.ttfts.length ? Math.round(b.ttfts.reduce((x, y) => x + y, 0) / b.ttfts.length) : 0;
    return '<tr><td>' + esc(k) + '</td><td>' + b.n + '</td>' +
      '<td class="' + (b.f ? 'bad' : 'ok') + '">' + b.f + '</td>' +
      '<td>' + ms(pct(b.lats, 0.50)) + '</td><td>' + ms(pct(b.lats, 0.95)) + '</td><td>' + ms(avgT) + '</td></tr>';
  });
  $('#usageProviders').innerHTML = provRows.length ? provRows.join('') :
    '<tr><td colspan="6" style="color:var(--dim2);padding:14px">No requests yet.</td></tr>';

  const rows = (j.events || []).map(e => {
    const ok = e.status >= 200 && e.status < 300;
    let time = '—';
    try { time = new Date(e.ts).toLocaleTimeString(); } catch (err) {}
    return '<tr>' +
      '<td>' + esc(time) + '</td>' +
      '<td>' + esc(e.kind || '') + '</td>' +
      '<td>' + esc(e.provider || '—') + '</td>' +
      '<td><code>' + esc(e.model || '—') + '</code></td>' +
      '<td class="' + (ok ? 'ok' : 'bad') + '">' + (e.status || (ok ? 200 : '—')) + '</td>' +
      '<td>' + (e.latencyMs ? e.latencyMs + ' ms' : '—') + '</td>' +
      '<td>' + (e.ttftMs ? e.ttftMs + ' ms' : '—') + '</td>' +
      '<td>' + ((e.inTok || e.outTok) ? (e.inTok || 0) + ' / ' + (e.outTok || 0) : '—') + '</td>' +
      '</tr>';
  });
  $('#usageLog').innerHTML = rows.length ? rows.join('') : '<tr><td colspan="8" style="color:var(--dim2);padding:14px">No requests yet.</td></tr>';
}
$('#usageRefresh').addEventListener('click', renderUsage);
$('#updateDismiss').addEventListener('click', () => $('#updateBar').classList.add('hidden'));

/* ---------------- tabs ---------------- */
function activateTab(name) {
  $$('#tabs button').forEach(x => x.classList.toggle('active', x.dataset.tab === name));
  $$('.view').forEach(v => v.classList.toggle('active', v.id === 'view-' + name));
  if (name === 'server') refreshState();
  if (name === 'settings') { renderChainPreview(); renderQuotas(); renderClientKeys(); }
  if (name === 'usage') { renderUsage(); renderInspector(); }
}
$('#tabs').addEventListener('click', e => {
  const b = e.target.closest('button[data-tab]');
  if (!b) return;
  location.hash = b.dataset.tab;
  activateTab(b.dataset.tab);
});

function updateHeaderStatus() {
  if (!S.state) return;
  $('#srvDot').className = 'dot' + (S.state.apiRunning ? ' on' : '');
  $('#srvChip').textContent = S.state.apiRunning ? 'API on :' + S.state.settings.apiPort : 'Server off';
}

loadState().catch(err => {
  document.body.innerHTML = '<div style="padding:40px;font-family:monospace;color:#ff8b96">Failed to load XreeAI state: ' + esc(err.message) + '</div>';
});
setInterval(async () => {
  if (!S.state) return;
  try {
    const r = await fetch('/api/server/status');
    const j = await r.json();
    if (S.state.apiRunning !== j.running) {
      S.state.apiRunning = j.running;
      updateHeaderStatus();
      if ($('#view-server').classList.contains('active')) renderServer();
    }
  } catch (e) {}
}, 10000);
</script>
</body>
</html>)XREE_HTML";
