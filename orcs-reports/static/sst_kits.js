(()=>{'use strict';
const el=id=>document.getElementById(id);let overview=null,pending=null,loadVersion=0,returnAfterLogin=false;
function token(){return sessionStorage.getItem('orcs_sst_token')||''}
async function api(path,options={}){const r=await fetch('/api/sst-kits'+path,{...options,headers:{'Content-Type':'application/json','Authorization':'Bearer '+token()}});const d=await r.json();if(!r.ok)throw Error(d.error||'Kit request failed');return d}
function node(tag,value,cls){const n=document.createElement(tag);n.textContent=value;if(cls)n.className=cls;return n}
function button(label,fn){const b=node('button',label);b.type='button';b.onclick=fn;return b}
function input(label,key,required=true){const l=node('label',label);const i=document.createElement('input');i.name=key;i.required=required;i.maxLength=200;l.append(i);return l}
function open(action,kit,product){pending={action,kit,product};el('kit-inputs').replaceChildren();el('kit-dialog-status').textContent='';el('kit-dialog-title').textContent=({create:'Add New Kit',collect:'Collect SST Kit',return:'Return to Warehouse',add_component:'Add component',restock:'Restock missing component',use_component:'Use component for BreakFix'})[action];const missing=(kit?.components||[]).filter(x=>!x.serial);el('kit-dialog-description').textContent=action==='collect'&&missing.length?'WARNING: This kit is missing '+missing.map(x=>x.product).join(', ')+'. By collecting it you accept responsibility for restocking these components.':action==='return'?'Confirm the kit has physically been returned to the warehouse. Missing component records will remain.':'';const inputs=el('kit-inputs');if(action==='create')inputs.append(input('Kit number','kit_number'));if(action==='add_component')inputs.append(input('Product','product'),input('Serial Number','serial'));if(action==='restock')inputs.append(input('New Serial Number','serial'));if(action==='use_component')inputs.append(input('Call reference','call_ref'),input('RDL','rdl'));if(action==='collect'&&missing.length){const l=node('label','I acknowledge the missing components and accept responsibility for restocking them. ');const i=document.createElement('input');i.type='checkbox';i.name='accept_missing';i.required=true;l.prepend(i);inputs.append(l)}el('kit-dialog').showModal()}
function render(){const signed=!!token();el('sst-kit-workspace').hidden=!signed;el('kit-login').hidden=signed;el('kit-create').hidden=!overview?.is_admin;const cards=el('kit-cards');cards.replaceChildren();if(!signed)return;for(const kit of overview?.kits||[]){const missing=kit.components.filter(x=>!x.serial);const mine=kit.holder_id===overview.user_id;const card=node('article','','inv-card');card.append(node('h3','SST Kit '+String(kit.kit_number).padStart(2,'0')),node('p',missing.length?'⚠ Restock Required — '+missing.length+' missing':'✓ '+(kit.components.length?'Complete':'Empty — add components'),'hint'),node('p',kit.holder_id?(mine?'Assigned to you':'Assigned to another technician'):'Available at Warehouse','hint'));for(const c of kit.components){const row=node('p',c.product+' — '+(c.serial||'⚠ MISSING'),'inv-serial');card.append(row);if(!c.serial)card.append(node('p','Originally missing under: '+(c.missing_by||'unknown')+' · Current restock owner: '+(c.restock_owner||'unassigned'),'hint'));if((mine||overview.is_admin&&!kit.holder_id)&&!c.serial)card.append(button('Restock '+c.product,()=>open('restock',kit,c.product)));if(mine&&c.serial)card.append(button('Use '+c.product,()=>open('use_component',kit,c.product)))}const actions=node('div','','actions');if(!kit.holder_id)actions.append(button('Collect Kit',()=>open('collect',kit)));if(mine)actions.append(button('Return to Warehouse',()=>open('return',kit)));if(mine||overview.is_admin&&!kit.holder_id)actions.append(button('Add Component',()=>open('add_component',kit)));if(overview.is_admin)actions.append(button('Documents',()=>openDocuments(kit)));card.append(actions);cards.append(card)}if(!overview?.kits?.length)cards.append(node('p','No SST kits created yet.','hint'))}
async function load(){
  const version=++loadVersion,session=token();
  if(!session){overview=null;render();return}
  if(el('sst-kits-view').hidden)return;
  render();
  if(!overview){el('kit-cards').replaceChildren();el('kit-status').textContent='Loading SST kits…'}
  try{
    const result=await api('');
    if(version!==loadVersion||token()!==session)return;
    overview=result;
    render();el('kit-status').textContent='SST kits updated.';
  }catch(e){if(version!==loadVersion||token()!==session)return;overview=null;render();el('kit-status').textContent=e.message}
}
el('kit-refresh').onclick=load;el('kit-create').onclick=()=>open('create');el('kit-cancel').onclick=()=>el('kit-dialog').close();
el('kit-form').onsubmit=async e=>{e.preventDefault();const {action,kit,product}=pending;const fd=new FormData(e.currentTarget);const data=Object.fromEntries(fd.entries());if(kit)data.kit_id=kit.id;if(product)data.product=product;if(action==='create')data.kit_number=Number(data.kit_number);if(action==='collect')data.accept_missing=!!fd.get('accept_missing');const b=el('kit-confirm');b.disabled=true;try{await api('/action',{method:'POST',body:JSON.stringify({action,data})});el('kit-dialog').close();await load()}catch(err){el('kit-dialog-status').textContent=err.message}finally{b.disabled=false}};
let documents=null;
function closeDocuments(){
  documents=null;
  const dialog=el('kit-doc-dialog');
  if(dialog.open)dialog.close();
  el('kit-doc-form').reset();
  el('kit-doc-list').replaceChildren();
  el('kit-doc-status').textContent='';
  el('kit-doc-more').hidden=true;
}
function openDocuments(kit){
  if(!overview?.is_admin||!token())return;
  closeDocuments();
  const context={id:kit.id,session:token(),next:0};
  documents=context;
  el('kit-doc-title').textContent='Documents • SST Kit '+String(kit.kit_number).padStart(2,'0');
  el('kit-doc-upload').disabled=false;
  el('kit-doc-dialog').showModal();
  loadDocuments(context);
}
el('kit-doc-close').onclick=closeDocuments;
el('kit-doc-dialog').addEventListener('cancel',e=>{e.preventDefault();closeDocuments()});
function docActive(context){return context&&documents===context&&context.session===token()}
function docStatus(context,message){if(docActive(context))el('kit-doc-status').textContent=message}
async function docRequest(context,suffix='',options={}){
  if(!docActive(context))throw Error('Open the kit documents again.');
  const r=await fetch('/api/sst-kits/'+encodeURIComponent(context.id)+'/documents'+suffix,{
    ...options,headers:{Authorization:'Bearer '+context.session},cache:'no-store',
  });
  if(!r.ok){let error;try{error=(await r.json()).error}catch{}throw Error(error||'Document request failed.')}
  return r;
}
async function loadDocuments(context,append=false){
  if(!docActive(context)||context.loading||(append&&context.next==null))return;
  context.loading=true;
  const list=el('kit-doc-list'),more=el('kit-doc-more');
  more.disabled=true;docStatus(context,'Loading documents…');
  try{
    const data=await(await docRequest(context,'?offset='+(append?context.next:0))).json();
    if(!docActive(context))return;
    if(!append)list.replaceChildren();
    for(const file of data.documents){
      const row=node('div','','kit-file-row');
      const info=node('div','','kit-file-name');
      info.append(node('strong',file.filename));
      const size=Number.isFinite(file.size)?Math.ceil(file.size/1024)+' KB':'';
      const date=file.created_at?new Date(file.created_at).toLocaleString():'';
      if(size||date)info.append(node('p',[size,date].filter(Boolean).join(' · '),'hint'));
      row.append(info,button('Download',()=>downloadDocument(context,file)));
      list.append(row);
    }
    if(!list.children.length)list.append(node('p','No documents attached yet.','hint'));
    context.next=data.next_offset;
    more.hidden=context.next==null;
    docStatus(context,context.uploaded?'Document attached.':'');
    context.uploaded=false;
  }catch(error){docStatus(context,error.message)}
  finally{context.loading=false;if(docActive(context))more.disabled=false}
}
el('kit-doc-more').onclick=()=>loadDocuments(documents,true);
el('kit-doc-form').onsubmit=async e=>{
  e.preventDefault();
  const context=documents,file=el('kit-doc-file').files[0];
  if(!docActive(context)||!file||context.uploading||context.loading)return;
  if(file.size>3*1024*1024){docStatus(context,'Choose a file no larger than 3 MB.');return}
  const data=new FormData();data.append('file',file);
  context.uploading=true;el('kit-doc-upload').disabled=true;docStatus(context,'Attaching document…');
  try{
    await docRequest(context,'',{method:'POST',body:data});
    if(!docActive(context))return;
    el('kit-doc-form').reset();
    context.uploaded=true;
    await loadDocuments(context);
  }catch(error){docStatus(context,error.message)}
  finally{context.uploading=false;if(docActive(context))el('kit-doc-upload').disabled=false}
};
async function downloadDocument(context,file){
  try{
    const blob=await(await docRequest(context,'/'+encodeURIComponent(file.id))).blob();
    if(!docActive(context))return;
    const url=URL.createObjectURL(blob),link=node('a','');
    link.href=url;link.download=file.filename;
    document.body.append(link);link.click();link.remove();
    setTimeout(()=>URL.revokeObjectURL(url),10000);
  }catch(error){docStatus(context,error.message)}
}
el('kit-sign-in').onclick=()=>{returnAfterLogin=true;el('account-sign-in').click()};
document.addEventListener('orcs-tab',event=>{if(event.detail==='sst-kits')load();else closeDocuments()});
document.addEventListener('orcs-session',()=>{
  ++loadVersion;overview=null;pending=null;
  if(el('kit-dialog').open)el('kit-dialog').close();
  closeDocuments();render();
  if(returnAfterLogin&&token()){returnAfterLogin=false;el('sst-kits-tab').click()}else load();
});
document.addEventListener('DOMContentLoaded',load);
})();