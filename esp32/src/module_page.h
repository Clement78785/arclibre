// Page /module du module Wi-Fi : integree au programme, elle reste disponible meme si les
// fichiers de l'appli sont absents ou abimes (elle permet justement de les retelecharger).
#pragma once
#include <pgmspace.h>

static const char MODULE_PAGE[] PROGMEM = R"rawliteral(<!doctype html>
<html lang="fr"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Module ArcLibre</title>
<style>
:root{color-scheme:dark;--bg:#1b2128;--card:#262d35;--txt:#e8edf2;--mut:#9aa7b4;--acc:#f08a24;--ok:#4caf7a;--err:#e5534b}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--txt);font:16px/1.45 system-ui,-apple-system,sans-serif;padding:16px;max-width:560px;margin:auto}
h1{font-size:22px;margin:4px 0 16px}h2{font-size:17px;margin:0 0 8px}
.card{background:var(--card);border-radius:12px;padding:14px;margin-bottom:14px}
p{margin:6px 0;color:var(--mut)}b{color:var(--txt)}
button,.btn{display:block;width:100%;padding:12px;border:0;border-radius:10px;background:#3a4450;color:var(--txt);font:inherit;font-weight:600;margin-top:10px;text-align:center;text-decoration:none}
.primary{background:var(--acc);color:#1b2128}
input{width:100%;padding:10px;border-radius:8px;border:1px solid #3a4450;background:var(--bg);color:var(--txt);font:inherit;margin-top:6px}
.ok{color:var(--ok)}.err{color:var(--err)}
progress{width:100%;margin-top:8px}
</style></head><body>
<h1>Module Wi-Fi ArcLibre</h1>
<a class="btn primary" href="/">Ouvrir ArcLibre</a>

<section class="card">
<h2>Appli</h2>
<p>Version dans le module : <b id="loc">…</b></p>
<p>Derni&egrave;re version en ligne : <b id="web">…</b></p>
<button id="upd">Mettre &agrave; jour l&rsquo;appli depuis Internet</button>
<progress id="prog" hidden></progress>
<p id="msg"></p>
<p>Le t&eacute;l&eacute;phone doit avoir acc&egrave;s &agrave; Internet pendant la mise &agrave; jour : donn&eacute;es mobiles activ&eacute;es, ou module reli&eacute; au Wi-Fi de l&rsquo;atelier (ci-dessous).</p>
</section>

<section class="card">
<h2>Wi-Fi de l&rsquo;atelier (facultatif)</h2>
<p id="net">…</p>
<p>Reli&eacute; &agrave; votre box, le module reste joignable &agrave; l&rsquo;adresse <b>http://arclibre.local</b> sans quitter votre Wi-Fi habituel (qui donne Internet). Son propre r&eacute;seau &laquo; ArcLibre &raquo; reste toujours disponible.</p>
<input id="ssid" placeholder="Nom du r&eacute;seau" autocapitalize="off" autocorrect="off">
<input id="pass" type="password" placeholder="Mot de passe">
<button id="savewifi">Enregistrer et red&eacute;marrer le module</button>
</section>

<section class="card">
<h2>Liaison avec la machine (GRBL)</h2>
<p id="grbl">…</p>
<p>Deux broches de l&rsquo;ESP32 doivent &ecirc;tre reli&eacute;es &agrave; la liaison s&eacute;rie de la carte GRBL. Si vous ne savez pas lesquelles, allumez la machine et touchez <b>D&eacute;tecter</b> : le module essaie les broches usuelles et garde celles o&ugrave; GRBL r&eacute;pond.</p>
<button id="detect" class="primary">D&eacute;tecter le c&acirc;blage</button>
<div style="display:flex;gap:8px">
<input id="rx" type="number" min="0" max="39" placeholder="RX">
<input id="tx" type="number" min="0" max="33" placeholder="TX">
<input id="baud" type="number" min="1200" placeholder="Bauds">
</div>
<button id="saveser">Enregistrer ces broches</button>
<p id="smsg"></p>
</section>

<section class="card">
<h2>Mot de passe du r&eacute;seau &laquo; ArcLibre &raquo;</h2>
<p>Toute personne qui rejoint ce r&eacute;seau peut piloter la machine : changez le mot de passe d&rsquo;origine (<b>arclibre</b>), 8 caract&egrave;res au minimum.</p>
<input id="appass" type="password" placeholder="Nouveau mot de passe" autocomplete="new-password">
<button id="savepw">Enregistrer et red&eacute;marrer le module</button>
<p id="pmsg"></p>
</section>

<section class="card">
<h2>Programme du module</h2>
<p>Version du programme : <b id="fw">…</b>. Pour le mettre &agrave; jour, t&eacute;l&eacute;chargez <b>ArcLibre-ESP32-programme.bin</b> depuis la page des versions (releases) du d&eacute;p&ocirc;t GitHub, puis choisissez-le ici.</p>
<input id="bin" type="file" accept=".bin,application/octet-stream">
<button id="flash">Installer le programme</button>
<p id="fmsg"></p>
</section>

<script>
const BASE = 'https://clement78785.github.io/arclibre/';
const $ = (id) => document.getElementById(id);
const verOf = (t) => (t.match(/const VERSION = '([^']+)'/) || [])[1];
const filesOf = (t) => ((t.match(/const FILES = \[([^\]]*)\]/) || [])[1] || '').match(/'[^']+'/g).map((s) => s.slice(1, -1));
function cmp(a, b) {
  const pa = String(a).split(/[.-]/), pb = String(b).split(/[.-]/);
  for (let i = 0; i < Math.max(pa.length, pb.length); i++) {
    const x = pa[i] || '0', y = pb[i] || '0';
    const c = /^\d+$/.test(x) && /^\d+$/.test(y) ? (+x) - (+y) : x.localeCompare(y);
    if (c) return c;
  }
  return 0;
}
async function info() {
  try {
    const i = await (await fetch('/api/info', { cache: 'no-store' })).json();
    $('fw').textContent = i.fw;
    $('net').innerHTML = i.sta
      ? 'R&eacute;seau enregistr&eacute; : <b>' + i.sta.replace(/</g, '&lt;') + '</b> — ' + (i.staOk ? '<span class="ok">connect&eacute; (' + i.staIp + ')</span>' : '<span class="err">non connect&eacute;</span>')
      : 'Aucun r&eacute;seau enregistr&eacute;.';
    $('ssid').value = i.sta || '';
    $('rx').value = i.rx; $('tx').value = i.tx; $('baud').value = i.baud;
    $('grbl').innerHTML = (i.grblAge >= 0 && i.grblAge < 5000)
      ? '<span class="ok">GRBL r&eacute;pond (' + (i.grbl || 'ok') + ')</span> — broches RX ' + i.rx + ', TX ' + i.tx + ', ' + i.baud + ' bauds'
      : '<span class="err">GRBL ne r&eacute;pond pas</span> — broches RX ' + i.rx + ', TX ' + i.tx + ', ' + i.baud + ' bauds. La machine est-elle allum&eacute;e ?';
  } catch (e) {}
  try {
    $('loc').textContent = verOf(await (await fetch('/sw.js', { cache: 'no-store' })).text()) || 'aucune';
  } catch (e) { $('loc').textContent = 'aucune'; }
  try {
    $('web').textContent = verOf(await (await fetch(BASE + 'sw.js?t=' + Date.now(), { cache: 'no-store' })).text()) || '?';
  } catch (e) { $('web').textContent = 'pas d’accès à Internet'; }
}
async function post(url, body) {
  const r = await fetch(url, { method: 'POST', body });
  if (!r.ok) throw new Error('le module a refusé (' + url + ')');
  return r.json();
}
$('upd').onclick = async () => {
  const b = $('upd'), msg = $('msg'), prog = $('prog');
  b.disabled = true; msg.className = ''; msg.textContent = 'Lecture de la version en ligne…';
  try {
    let sw;
    try { sw = await (await fetch(BASE + 'sw.js?t=' + Date.now(), { cache: 'no-store' })).text(); }
    catch (e) { throw new Error('pas d’accès à Internet depuis le téléphone'); }
    const v = verOf(sw), files = filesOf(sw).filter((f) => f !== './');
    if (!v || !files.includes('app.js')) throw new Error('version en ligne illisible');
    files.push('sw.js');
    await post('/api/stage/clear');
    prog.hidden = false; prog.max = files.length; prog.value = 0;
    for (const f of files) {
      msg.textContent = 'Téléchargement : ' + f;
      let blob;
      if (f === 'sw.js') blob = new Blob([sw]);
      else {
        const r = await fetch(BASE + f + '?v=' + v, { cache: 'no-store' });
        if (!r.ok) throw new Error(f + ' introuvable en ligne');
        blob = await r.blob();
        if (f === 'app.js' && !(await blob.text()).includes('"' + v + '"')) throw new Error('la mise en ligne n’est pas terminée, réessayez dans quelques minutes');
      }
      const fd = new FormData();
      fd.append('file', blob, f.split('/').pop());
      await post('/api/stage?path=' + encodeURIComponent(f), fd);
      prog.value++;
    }
    const r = await post('/api/stage/commit');
    msg.className = 'ok'; msg.textContent = 'Appli ' + v + ' installée (' + r.files + ' fichiers).';
    info();
  } catch (e) {
    msg.className = 'err'; msg.textContent = 'Échec : ' + e.message + '. L’appli déjà installée n’a pas été modifiée.';
    fetch('/api/stage/clear', { method: 'POST' }).catch(() => {});
  }
  prog.hidden = true; b.disabled = false;
};
$('savewifi').onclick = async () => {
  const fd = new URLSearchParams({ ssid: $('ssid').value.trim(), pass: $('pass').value });
  try { await fetch('/api/wifi', { method: 'POST', body: fd }); } catch (e) {}
  $('net').textContent = 'Le module redémarre… Rechargez cette page dans quelques secondes.';
};
$('detect').onclick = async () => {
  const m = $('smsg'), b = $('detect');
  b.disabled = true; m.className = ''; m.textContent = 'Recherche du câblage… (quelques secondes)';
  try {
    const r = await (await fetch('/api/serial/detect', { method: 'POST' })).json();
    if (r.ok) { m.className = 'ok'; m.textContent = 'Trouvé : RX ' + r.rx + ', TX ' + r.tx + '. Réglage enregistré.'; }
    else { m.className = 'err'; m.textContent = r.error || 'GRBL ne répond sur aucune paire de broches usuelle : vérifiez que la machine est allumée, la masse commune et le niveau 3,3 V sur RX, ou saisissez les broches à la main.'; }
  } catch (e) { m.className = 'err'; m.textContent = 'Le module n’a pas répondu.'; }
  b.disabled = false; info();
};
$('saveser').onclick = async () => {
  const fd = new URLSearchParams({ rx: $('rx').value, tx: $('tx').value, baud: $('baud').value });
  try {
    const r = await fetch('/api/serial', { method: 'POST', body: fd });
    if (!r.ok) throw 0;
    $('smsg').className = 'ok'; $('smsg').textContent = 'Enregistré : le module redémarre. Rechargez la page dans quelques secondes.';
  } catch (e) { $('smsg').className = 'err'; $('smsg').textContent = 'Valeurs refusées (broches 6 à 11 interdites, TX de 0 à 33).'; }
};
$('savepw').onclick = async () => {
  const pw = $('appass').value;
  if (pw.length < 8) { $('pmsg').className = 'err'; $('pmsg').textContent = '8 caractères au minimum.'; return; }
  try {
    const r = await fetch('/api/serial', { method: 'POST', body: new URLSearchParams({ appass: pw }) });
    if (!r.ok) throw 0;
    $('pmsg').className = 'ok'; $('pmsg').textContent = 'Le module redémarre : rejoignez de nouveau le réseau ArcLibre avec ce mot de passe.';
  } catch (e) { $('pmsg').className = 'err'; $('pmsg').textContent = 'Mot de passe refusé.'; }
};
$('flash').onclick = async () => {
  const f = $('bin').files[0], m = $('fmsg');
  if (!f) { m.textContent = 'Choisissez d’abord le fichier .bin.'; return; }
  m.className = ''; m.textContent = 'Envoi du programme… ne coupez pas le module.';
  const fd = new FormData(); fd.append('firmware', f, f.name);
  try {
    const r = await fetch('/api/firmware', { method: 'POST', body: fd });
    if (!r.ok) throw 0;
    m.className = 'ok'; m.textContent = 'Programme installé : le module redémarre.';
  } catch (e) { m.className = 'err'; m.textContent = 'Échec de l’installation (découpe en cours ou fichier incorrect). Le programme actuel est conservé.'; }
};
info();
</script>
</body></html>)rawliteral";
