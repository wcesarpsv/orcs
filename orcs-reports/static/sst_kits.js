(()=>{'use strict';
const el=id=>document.getElementById(id);let overview=null,pending=null,loadVersion=0,returnAfterLogin=false,myCustody={},historyState=null;
function token(){return sessionStorage.getItem('orcs_sst_token')||''}
async function api(path,options={}){const r=await fetch('/api/sst-kits'+path,{...options,headers:{'Content-Type':'application/json','Authorization':'Bearer '+token()}});const d=await r.json();if(!r.ok)throw Error(d.error||'Kit request failed');return d}
function node(tag,value,cls){const n=document.createElement(tag);n.textContent=value;if(cls)n.className=cls;return n}
function button(label,fn){const b=node('button',label);b.type='button';b.onclick=fn;return b}
function input(label,key){
  const labelNode=node('label',label), field=document.createElement('input');
  field.name=key;field.required=true;field.maxLength=200;
  if(key==='serial'){field.autocomplete='off';field.setAttribute('autocapitalize','characters');field.spellcheck=false}
  labelNode.append(field);
  return labelNode;
}
function kitName(kit){return 'SST Kit '+String(kit?.kit_number??'').padStart(2,'0')}
function open(action,kit,product){pending={action,kit,product};el('kit-inputs').replaceChildren();el('kit-dialog-status').textContent='';el('kit-dialog-title').textContent=({create:'Add New Kit',collect:'Collect '+kitName(kit),return:'Return '+kitName(kit)+' to Warehouse',add_component:'Add component to '+kitName(kit),restock:'Restock missing component',use_component:'Use component for BreakFix'})[action];const missing=(kit?.components||[]).filter(x=>!x.serial);el('kit-dialog-description').textContent=action==='collect'&&missing.length?'WARNING: This kit is missing '+missing.map(x=>x.product).join(', ')+'. By collecting it you accept responsibility for restocking these components.':action==='return'?'Confirm the kit has physically been returned to the warehouse. Missing component records will remain.':action==='add_component'?'Enter the component name and the serial number from its label.':'';const inputs=el('kit-inputs');if(action==='create')inputs.append(input('Kit number','kit_number'));if(action==='add_component')inputs.append(input('Component name','product'),input('Serial number (S/N)','serial'));el('kit-confirm').textContent=action==='add_component'?'Save component':action==='create'?'Create kit':'Confirm';if(action==='restock')inputs.append(input('New Serial Number','serial'));if(action==='use_component')inputs.append(input('Call reference','call_ref'),input('RDL','rdl'));if(action==='collect'&&missing.length){const l=node('label','I acknowledge the missing components and accept responsibility for restocking them. ');const i=document.createElement('input');i.type='checkbox';i.name='accept_missing';i.required=true;l.prepend(i);inputs.append(l)}el('kit-dialog').showModal()}
function render(){
  const signed=!!token(),cards=el('kit-cards');
  el('sst-kit-workspace').hidden=!signed;el('kit-login').hidden=signed;
  el('kit-create').hidden=!overview?.is_admin;
  cards.replaceChildren();
  renderMyKit();
  if(!signed)return;
  for(const kit of overview?.kits||[]){
    const missing=kit.components.filter(x=>!x.serial),mine=kit.holder_id===overview.user_id;
    const canManage=mine||overview.is_admin&&!kit.holder_id;
    const card=node('article','','inv-card');
    card.append(node('h3',kitName(kit)),
      node('p',kit.holder_id?(mine?'Assigned to you':'Assigned to another technician'):'Available at Warehouse','hint'));
    const components=node('section','','kit-components');
    components.setAttribute('aria-label','Components in '+kitName(kit));
    components.append(node('h4','Components'),node('p',missing.length?missing.length+' missing • Restock required':kit.components.length?kit.components.length+' registered':'No components registered yet.','hint'));
    for(const c of kit.components){
      const row=node('div','','kit-component-row');
      row.append(node('strong',c.product),node('p',c.serial?'S/N: '+c.serial:'⚠ Missing','inv-serial'));
      if(!c.serial)row.append(node('p','Originally missing under: '+(c.missing_by||'unknown')+' · Current restock owner: '+(c.restock_owner||'unassigned'),'hint'));
      if(canManage&&!c.serial)row.append(button('Restock '+c.product,()=>open('restock',kit,c.product)));
      if(mine&&c.serial)row.append(button('Use '+c.product,()=>open('use_component',kit,c.product)));
      components.append(row);
    }
    if(canManage)components.append(button('Add Component',()=>open('add_component',kit)));
    card.append(components);
    const actions=node('div','','actions');
    if(!kit.holder_id)actions.append(button('Collect Kit',()=>open('collect',kit)));
    if(mine)actions.append(button('Return to Warehouse',()=>open('return',kit)));
    actions.append(button('History',()=>openHistory(kit)));
    if(actions.childElementCount)card.append(actions);
    cards.append(card);
  }
  if(!overview?.kits?.length)cards.append(node('p','No SST kits created yet.','hint'));
}
function activeKitView(){return !el('sst-kits-view').hidden||!el('inventory-view').hidden}
function movementStatus(message){el('kit-status').textContent=message;el('inv-kit-status').textContent=message}
function formatKitTime(value){
  const time=new Date(value);
  return value&&!Number.isNaN(time.valueOf())?new Intl.DateTimeFormat('en-CA',{timeZone:'America/Toronto',dateStyle:'medium',timeStyle:'short'}).format(time):'Not recorded';
}
function currentKit(){return overview?.kits?.find(kit=>kit.holder_id===overview.user_id)}
function renderMyKit(){
  const panel=el('inv-kit-panel'),current=currentKit(),list=el('inv-kit-current'),picker=el('inv-kit-select');
  const previous=picker.value;
  panel.hidden=!token();
  list.replaceChildren();
  picker.replaceChildren(new Option('Select a kit',''));
  const available=overview?.kits?.filter(kit=>!kit.holder_id)||[];
  for(const kit of available)picker.add(new Option(kitName(kit),kit.id));
  if(available.some(kit=>kit.id===previous))picker.value=previous;
  const availableToCollect=!!overview&&!current&&available.length>0;
  el('inv-kit-picker').hidden=!availableToCollect;
  el('inv-kit-collect').hidden=!availableToCollect;
  el('inv-kit-collect').disabled=!picker.value;
  el('inv-kit-return').hidden=!current;
  el('inv-kit-current-history').hidden=!current;
  el('inv-kit-history').disabled=!overview;
  if(!token())return;
  list.append(node('p',current?kitName(current)+' is in your inventory.':overview?'No kit assigned to you.':'Loading kit assignment…','kit-current-label'));
  for(const [key,label] of [['collected','Last collection'],['returned','Last warehouse return']]){
    const movement=myCustody[key];
    if(movement)list.append(node('p',label+': '+kitName(movement)+' · '+formatKitTime(movement.created_at)+' (Toronto)','hint'));
  }
}
async function load(){
  const version=++loadVersion,session=token();
  if(!session){overview=null;myCustody={};render();return}
  if(!activeKitView())return;
  render();
  if(!overview){el('kit-cards').replaceChildren();movementStatus('Loading SST kits…')}
  try{
    const result=await api('');
    if(version!==loadVersion||token()!==session)return;
    overview=result;
    render();movementStatus('SST kits updated.');
  }catch(e){
    if(version!==loadVersion||token()!==session)return;
    overview=null;myCustody={};render();movementStatus(e.message);return
  }
  if(!el('inventory-view').hidden){
    try{
      const history=await api('/history');
      if(version!==loadVersion||token()!==session)return;
      myCustody=history.custody||{};renderMyKit();
    }catch(e){if(version===loadVersion&&token()===session)el('inv-kit-status').textContent=e.message}
  }
}
el('inv-kit-select').onchange=()=>el('inv-kit-collect').disabled=!el('inv-kit-select').value;
el('inv-kit-collect').onclick=()=>{
  const kit=overview?.kits?.find(item=>item.id===el('inv-kit-select').value&&!item.holder_id);
  if(kit&&!currentKit())open('collect',kit);
};
el('inv-kit-return').onclick=()=>{const kit=currentKit();if(kit)open('return',kit)};
el('inv-kit-open').onclick=()=>el('sst-kits-tab').click();
el('inv-kit-history').onclick=()=>openHistory();
el('inv-kit-current-history').onclick=()=>{const kit=currentKit();if(kit)openHistory(kit)};
const movementLabels={created:'Kit created',collected:'Collected from warehouse',returned:'Returned to warehouse',
  component_added:'Component added',component_used:'Component used',component_restocked:'Component restocked'};
function closeHistory(){
  historyState=null;
  const dialog=el('kit-history-dialog');
  if(dialog.open)dialog.close();
  el('kit-history-rows').replaceChildren();
  el('kit-history-more').hidden=true;
}
function openHistory(kit){
  if(!token())return;
  closeHistory();
  const state={kit,session:token(),cursor:null,loading:false};
  historyState=state;
  el('kit-history-title').textContent=kit?'History • '+kitName(kit):'My SST kit movements';
  el('kit-history-scope').textContent='Times shown in Toronto time.';
  el('kit-history-dialog').showModal();
  loadHistory(state);
}
async function loadHistory(state,append=false){
  if(!state||state!==historyState||state.loading||append&&!state.cursor)return;
  state.loading=true;el('kit-history-more').disabled=true;
  const rows=el('kit-history-rows'),status=el('kit-history-status');
  status.textContent='Loading movements…';
  try{
    const path=(state.kit?'/'+encodeURIComponent(state.kit.id):'')+'/history'+(append?'?before='+encodeURIComponent(state.cursor):'');
    const result=await api(path,{cache:'no-store'});
    if(state!==historyState||token()!==state.session)return;
    if(!append)rows.replaceChildren();
    el('kit-history-scope').textContent=(result.scope==='kit'?'All movements for this kit.':'Shows your movements and warehouse returns of kits you held.')+' Times shown in Toronto time.';
    for(const event of result.events||[]){
      const row=node('article','','kit-movement-row');
      row.append(node('strong',(movementLabels[event.action]||'Kit movement')+(state.kit?'':' · '+kitName(event))),
        node('p',formatKitTime(event.created_at)+' · '+(event.technician||'Technician name not recorded'),'hint'));
      if(event.product)row.append(node('p',event.product+(event.serial?' · S/N: '+event.serial:''),'inv-serial'));
      const call=[event.call_ref?'Call: '+event.call_ref:'',event.rdl?'RDL: '+event.rdl:''].filter(Boolean);
      if(call.length)row.append(node('p',call.join(' · '),'hint'));
      rows.append(row);
    }
    if(!rows.childElementCount)rows.append(node('p','No movements recorded yet.','hint'));
    state.cursor=result.next_before;
    el('kit-history-more').hidden=!state.cursor;
    status.textContent='';
  }catch(e){if(state===historyState&&token()===state.session)status.textContent=e.message}
  finally{state.loading=false;if(state===historyState)el('kit-history-more').disabled=false}
}
el('kit-history-close').onclick=closeHistory;
el('kit-history-dialog').addEventListener('cancel',event=>{event.preventDefault();closeHistory()});
el('kit-history-more').onclick=()=>loadHistory(historyState,true);
el('kit-refresh').onclick=load;el('kit-create').onclick=()=>open('create');el('kit-cancel').onclick=()=>el('kit-dialog').close();
el('kit-form').onsubmit=async event=>{
  event.preventDefault();
  if(!pending||el('kit-confirm').disabled)return;
  const context=pending,{action,kit,product}=context,session=token();
  const fd=new FormData(event.currentTarget),data=Object.fromEntries(fd.entries());
  if(kit)data.kit_id=kit.id;
  if(product)data.product=product;
  if(action==='create')data.kit_number=Number(data.kit_number);
  if(action==='collect')data.accept_missing=!!fd.get('accept_missing');
  if(action==='add_component'||action==='restock'){
    data.serial=String(data.serial||'').trim();
    if(action==='add_component')data.product=String(data.product||'').trim();
    if(!data.product||!data.serial){el('kit-dialog-status').textContent='Enter the component name and its serial number.';return}
  }
  const b=el('kit-confirm');b.disabled=true;
  try{
    const result=await api('/action',{method:'POST',body:JSON.stringify({action,data})});
    if(token()!==session)return;
    if(pending===context)el('kit-dialog').close();
    await load();
    if(token()!==session||!activeKitView())return;
    if(action==='collect')movementStatus(kitName(kit)+' collected and added to My Inventory.');
    if(action==='return')movementStatus(kitName(kit)+' returned to the warehouse.');
    if(action==='add_component'||action==='restock')el('kit-status').textContent=data.product+' • S/N '+data.serial+' saved to '+kitName(kit)+'.';
    if(action==='create'){
      const created=overview?.kits?.find(entry=>entry.id===result.kit_id);
      if(created)el('kit-status').textContent=kitName(created)+' created. Choose Add Component inside the kit to register its parts.';
    }
  }catch(error){if(token()===session&&pending===context)el('kit-dialog-status').textContent=error.message}
  finally{b.disabled=false}
};
el('kit-sign-in').onclick=()=>{returnAfterLogin=true;el('account-sign-in').click()};
document.addEventListener('orcs-tab',event=>{
  closeHistory();
  if(el('kit-dialog').open)el('kit-dialog').close();
  if(['sst-kits','inventory'].includes(event.detail))load();
});
document.addEventListener('orcs-session',()=>{
  ++loadVersion;overview=null;pending=null;myCustody={};closeHistory();
  if(el('kit-dialog').open)el('kit-dialog').close();
  render();
  if(returnAfterLogin&&token()){returnAfterLogin=false;el('sst-kits-tab').click()}else load();
});
document.addEventListener('DOMContentLoaded',load);
})();