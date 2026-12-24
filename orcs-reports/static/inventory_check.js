'use strict';
(function (root) {
 const clean=v=>String(v??'').replace(/\u00a0/g,' ').trim();
 const nameKey=v=>clean(v).replace(/\s+/g,' ').toUpperCase();
 const model=v=>nameKey(v).replace(/\s*[-–—]\s*/g,'-');
 const serial=v=>clean(v).replace(/[\s'’*-]/g,'').toUpperCase();
 const cn=v=>clean(v).replace(/\s+/g,'').toUpperCase();
 const validSerial=v=>/^(?:EMONJC[0-9]{6}|P[0-9]{7}|MEC[0-9]{13}|[0-9]{12,16}|[0-9A-F]{16})$/.test(serial(v));
 const validCN=v=>/^(?:[GS][0-9]{5}|L[0-9]{6})$/.test(cn(v));
 const held=v=>['Available','Return pending'].includes(v);
 const models=['19INCH CARMANAH SIGN','30INCH NEW CARMANAH SIGN','30INCH CARMANAH SIGN','4.5 INCH BETSLIP RDR','QUAD BURSTER ASSY','BURSTER ASSY','DS4608 SCANNER -BLACK','DS4608 SCANNER','MAINBOARD ENCLOSURE','PRINTER VKP80III','PIN PAD'];
 const header=cells=>cells.length===4&&/^(?:technician(?: name)?|tech(?: name)?|name|assigned to|employee|user)$/i.test(clean(cells[0]))&&/product|component|description|model|item/i.test(clean(cells[1]))&&/cn|control/i.test(clean(cells[2]))&&/serial|s\/n|sn/i.test(clean(cells[3]));
 function parseCells(groups) {
  const rows=[], skipped=[];
  for(const raw of groups){const cells=raw.map(clean);if(cells.every(v=>!v)||header(cells))continue;
   if(cells.length!==4||!cells[0]||!cells[1]||!validSerial(cells[3])||(cells[2]&&!validCN(cells[2]))){skipped.push(cells.join(' | '));continue;}
   rows.push({person:cells[0],personKey:nameKey(cells[0]),product:cells[1],cn:cn(cells[2]),serial:serial(cells[3])});
  }
  return {rows,skipped};
 }
 function textGroups(value) {
  const lines=String(value).split(/\r?\n/).map(l=>l.replace(/\u00a0/g,' ')).filter(l=>l.trim());const groups=[];
  for(let i=0;i<lines.length;i++){
   const line=lines[i];
   if(line.includes('\t')){groups.push(line.split('\t'));continue;}
   if(line.includes('|')){const p=line.split('|').map(clean);if(!p[0])p.shift();if(!p.at(-1))p.pop();groups.push(p);continue;}
   const parts=line.trim().split(/ {2,}/);if(parts.length===4){groups.push(parts);continue;}
   const normalized=line.trim().replace(/\s+/g,' ');const tail=normalized.match(/^(.*?)\s+([GSL]\d{5,6})\s+(['’]?[A-Za-z0-9]+)$/i);
   if(tail){const head=tail[1];const m=models.find(p=>head.toUpperCase().endsWith(' '+p));if(m){groups.push([head.slice(0,head.length-m.length).trim(),m,tail[2],tail[3]]);continue;}}
   if(i+3<lines.length&&header(lines.slice(i,i+4))){i+=3;continue;}
   if(/^(?:technician(?: name)?|tech(?: name)?|name|assigned to)\s+(?:product|component|description|model|item)\s+(?:active )?cn\s+(?:serial(?: number)?|s\/n|sn)$/i.test(normalized))continue;
   if(i+3<lines.length&&validCN(lines[i+2])&&validSerial(lines[i+3])&&lines[i].trim()&&lines[i+1].trim()){groups.push(lines.slice(i,i+4));i+=3;continue;}
   groups.push([line]);
  }
  return groups;
 }
 function parseText(value){return parseCells(textGroups(value))}
 function compare(expected,inventory,complete){
  const groups=new Map(),actual=new Map(inventory.map(i=>[serial(i.serial),i])),seen=new Set(),out=[];
  for(const e of expected){if(!groups.has(e.serial))groups.set(e.serial,[]);groups.get(e.serial).push(e)}
  for(const [sn,entries] of groups){const e=entries[0],a=actual.get(sn),issues=[];seen.add(sn);
   if(entries.length>1)issues.push('Duplicate serial in the warehouse list — review source rows.');
   if(!a){out.push({type:entries.length>1?'review':'missing',expected:e,actual:null,issues:[...issues,'Not found in your inventory.']});continue;}
   if(model(e.product)!==model(a.product))issues.push('Product/model differs.');
   if(!e.cn||!cn(a.active_cn))issues.push(!e.cn?'Warehouse Active CN missing.':'Active CN missing in ORCS.');
   else if(e.cn!==cn(a.active_cn))issues.push('Active CN differs.');
   if(!held(a.status))issues.push('Not currently held in ORCS ('+a.status+').');
   out.push({type:issues.length?'review':'match',expected:e,actual:a,issues});
  }
  if(complete)for(const [sn,a] of actual)if(held(a.status)&&!seen.has(sn))out.push({type:'extra',expected:null,actual:a,issues:['In your current inventory, but not in the copied list.']});
  return out;
 }
 const helpers={parseText,parseCells,compare};
 if(typeof module!=='undefined'&&module.exports)module.exports=helpers;
 if(!root.document)return;
 const document=root.document,el=id=>document.getElementById(id),token=()=>Date.now()<Number(root.sessionStorage.getItem('orcs_sst_expiry')||0)?root.sessionStorage.getItem('orcs_sst_token')||'':'';
 let accountToken='',parsed=null,results=[],checkedName='',comparedComplete=false,checkedAt='',generation=0;
 function node(tag,text,cls){const n=document.createElement(tag);n.textContent=text;if(cls)n.className=cls;return n}
 function checkSession(){const auth=token();if(!auth||auth!==accountToken){generation++;accountToken=auth;parsed=null;results=[];el('check-paste').value='';el('check-selection').hidden=true;el('check-results').hidden=true;el('check-parse-status').textContent='';el('check-workspace').hidden=!auth;el('check-session').textContent=auth?'Signed in. Paste your warehouse list below.':'Sign in using My Inventory first, then reopen Inventory Check.';}return !!auth}
 function invalidate(){generation++;results=[];el('check-results').hidden=true;el('check-summary-label').hidden=true;el('check-copy-text').value='';el('check-copy-status').textContent='';}
 function resetParse(){invalidate();parsed=null;el('check-selection').hidden=true;el('check-parse-status').textContent='';}
 function accept(p){resetParse();parsed=p;const names=new Map();for(const r of p.rows)if(!names.has(r.personKey))names.set(r.personKey,r.person);el('check-person').replaceChildren(new Option('Select your name from the email',''));for(const [key,label] of names)el('check-person').add(new Option(label,key));el('check-complete').checked=false;el('check-complete').disabled=p.skipped.length>0;el('check-selection').hidden=!names.size;el('check-parse-status').textContent=p.rows.length+' valid row(s) across '+names.size+' name(s). '+(p.skipped.length?p.skipped.length+' unrecognized line(s); check the paste before comparing the complete list.':'Choose your own name.');if(p.skipped.length){const details=node('details',''),summary=node('summary','Review unrecognized lines');details.append(summary,node('pre',p.skipped.slice(0,10).join('\n')));el('check-parse-status').append(details);}if(names.size===1){el('check-person').value=names.keys().next().value;}selection();}
 function selection(){invalidate();const count=parsed?.rows.filter(r=>r.personKey===el('check-person').value).length||0;el('check-selected-count').textContent=count?count+' row(s) selected. Compare only your own name with your account.':'Select your own name.';el('check-compare').disabled=!count;}
 el('check-paste').addEventListener('input',resetParse);
 el('check-paste').addEventListener('paste',e=>{const html=e.clipboardData?.getData('text/html')||'';if(!html||html.length>1500000)return;const template=document.createElement('template');template.innerHTML=html;const rows=Array.from(template.content.querySelectorAll('tr')).map(tr=>Array.from(tr.children).filter(c=>['TD','TH'].includes(c.tagName)).map(c=>c.textContent));if(!rows.length)return;const p=parseCells(rows);if(!p.rows.length)return;e.preventDefault();el('check-paste').value=rows.map(r=>r.join('\t')).join('\n');accept(p);});
 el('check-parse').onclick=()=>{if(!checkSession())return;const value=el('check-paste').value;if(value.length>250000){resetParse();el('check-parse-status').textContent='The pasted table is too large. Copy a smaller section.';return;}accept(parseText(value))};
 el('check-clear').onclick=()=>{el('check-paste').value='';resetParse()};el('check-person').onchange=selection;el('check-complete').onchange=selection;
 async function getInventory(auth){const all=[];let offset=0;const seen=new Set(),serials=new Set();do{if(seen.has(offset)||seen.size>500)throw Error('Inventory paging could not be completed. Refresh and retry.');seen.add(offset);const r=await root.fetch('/api/inventory/items?offset='+offset,{headers:{Authorization:'Bearer '+auth},cache:'no-store'});if(auth!==token())throw Error('Your session changed. Sign in again.');const d=await r.json();if(!r.ok)throw Error(d.error||'Could not load your inventory.');if(!Array.isArray(d.items))throw Error('Inventory response incomplete. Retry.');for(const item of d.items){if(serials.has(serial(item.serial)))throw Error('Inventory changed while loading. Refresh and compare again.');serials.add(serial(item.serial));all.push(item)}offset=d.next_offset;if(offset!==null&&(!Number.isInteger(offset)||offset<0))throw Error('Inventory paging incomplete. Retry.')}while(offset!==null);return all}
 const labels={match:'Match',review:'Needs review',missing:'Missing in ORCS',extra:'Extra in ORCS'};
 function render(){const count={match:0,review:0,missing:0,extra:0};for(const r of results)count[r.type]++;el('check-summary').replaceChildren(...Object.keys(count).map(k=>node('span',k==='extra'&&!comparedComplete?'Extra: not checked':labels[k]+': '+count[k],'check-chip check-'+k)));el('check-note').textContent=comparedComplete?'Complete-list comparison. Extra means held in ORCS but absent from the warehouse list.':'Partial-list comparison: extra items were not checked. Confirm the full copied list and compare again to check extras.';el('check-asof').textContent=checkedName+' · '+checkedAt+' (Toronto)';el('check-rows').replaceChildren();for(const r of results){if(el('check-filter').value==='differences'&&r.type==='match')continue;const c=node('article','','check-row check-'+r.type);c.append(node('span',labels[r.type],'check-chip check-'+r.type),node('h3',r.expected?.serial||r.actual.serial),node('p','Warehouse: '+(r.expected?r.expected.product+' · CN '+(r.expected.cn||'—'):'—')),node('p','ORCS: '+(r.actual?r.actual.product+' · CN '+(r.actual.active_cn||'—')+' · '+r.actual.status:'—')));for(const issue of r.issues)c.append(node('p',issue,'hint'));el('check-rows').append(c)}if(!el('check-rows').children.length)el('check-rows').append(node('p','No matching results for this filter.','hint'));el('check-results').hidden=false;}
 el('check-filter').onchange=render;
 el('check-compare').onclick=async()=>{if(!checkSession()||!parsed)return;const key=el('check-person').value,rows=parsed.rows.filter(r=>r.personKey===key);if(!rows.length)return;invalidate();const run=generation,auth=token(),complete=el('check-complete').checked&&!parsed.skipped.length,b=el('check-compare');b.disabled=true;el('check-parse-status').textContent='Comparing with your current inventory…';try{const inv=await getInventory(auth);if(run!==generation||auth!==token())return;results=compare(rows,inv,complete);comparedComplete=complete;checkedName=rows[0].person;checkedAt=new Intl.DateTimeFormat('en-CA',{timeZone:'America/Toronto',dateStyle:'medium',timeStyle:'short'}).format(new Date());render();el('check-parse-status').textContent='Comparison complete. No stock changes made.';}catch(e){if(run===generation)el('check-parse-status').textContent=e.message;}finally{if(run===generation)b.disabled=false;}};
 el('check-copy').onclick=async()=>{if(!checkSession()||!results.length)return;const counts={match:0,review:0,missing:0,extra:0};for(const r of results)counts[r.type]++;const lines=['Hi Anand,','', 'I compared my inventory in ORCS with your list ('+checkedAsOf()+').','Matching: '+counts.match+'; needs review: '+counts.review+'; missing in ORCS: '+counts.missing+'; extras: '+(comparedComplete?counts.extra:'not checked (partial list)')+'.'];for(const r of results.filter(r=>r.type!=='match'))lines.push('- '+(r.expected?.serial||r.actual.serial)+': '+r.issues.join(' ')+(r.expected?' Warehouse: '+r.expected.product+' / '+(r.expected.cn||'—')+'.':'')+(r.actual?' ORCS: '+r.actual.product+' / '+(r.actual.active_cn||'—')+' / '+r.actual.status+'.':''));lines.push('','This compares the records only; physical stock still needs to be verified.');const summary=lines.join('\n');el('check-summary-label').hidden=false;el('check-copy-text').value=summary;try{await root.navigator.clipboard.writeText(summary);el('check-copy-status').textContent='Summary copied.';}catch{el('check-copy-text').focus();el('check-copy-text').select();el('check-copy-status').textContent='Select and copy the summary.';}};
 function checkedAsOf(){return checkedAt+' Toronto'}
 root.addEventListener('focus',checkSession);root.addEventListener('storage',checkSession);root.addEventListener('pagehide',()=>{el('check-paste').value='';resetParse()});checkSession();
})(typeof window!=='undefined'?window:globalThis);
