(()=>{'use strict';
const el=id=>document.getElementById(id);let overview=null,pending=null,loadVersion=0,returnAfterLogin=false;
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
function open(action,kit,product){pending={action,kit,product};el('kit-inputs').replaceChildren();el('kit-dialog-status').textContent='';el('kit-dialog-title').textContent=({create:'Add New Kit',collect:'Collect SST Kit',return:'Return to Warehouse',add_component:'Add component to '+kitName(kit),restock:'Restock missing component',use_component:'Use component for BreakFix'})[action];const missing=(kit?.components||[]).filter(x=>!x.serial);el('kit-dialog-description').textContent=action==='collect'&&missing.length?'WARNING: This kit is missing '+missing.map(x=>x.product).join(', ')+'. By collecting it you accept responsibility for restocking these components.':action==='return'?'Confirm the kit has physically been returned to the warehouse. Missing component records will remain.':action==='add_component'?'Enter the component name and the serial number from its label.':'';const inputs=el('kit-inputs');if(action==='create')inputs.append(input('Kit number','kit_number'));if(action==='add_component')inputs.append(input('Component name','product'),input('Serial number (S/N)','serial'));el('kit-confirm').textContent=action==='add_component'?'Save component':action==='create'?'Create kit':'Confirm';if(action==='restock')inputs.append(input('New Serial Number','serial'));if(action==='use_component')inputs.append(input('Call reference','call_ref'),input('RDL','rdl'));if(action==='collect'&&missing.length){const l=node('label','I acknowledge the missing components and accept responsibility for restocking them. ');const i=document.createElement('input');i.type='checkbox';i.name='accept_missing';i.required=true;l.prepend(i);inputs.append(l)}el('kit-dialog').showModal()}
function render(){
  const signed=!!token(),cards=el('kit-cards');
  el('sst-kit-workspace').hidden=!signed;el('kit-login').hidden=signed;
  el('kit-create').hidden=!overview?.is_admin;
  cards.replaceChildren();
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
    if(actions.childElementCount)card.append(actions);
    cards.append(card);
  }
  if(!overview?.kits?.length)cards.append(node('p','No SST kits created yet.','hint'));
}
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
    if(token()!==session||el('sst-kits-view').hidden)return;
    if(action==='add_component'||action==='restock')el('kit-status').textContent=data.product+' • S/N '+data.serial+' saved to '+kitName(kit)+'.';
    if(action==='create'){
      const created=overview?.kits?.find(entry=>entry.id===result.kit_id);
      if(created)el('kit-status').textContent=kitName(created)+' created. Choose Add Component inside the kit to register its parts.';
    }
  }catch(error){if(token()===session&&pending===context)el('kit-dialog-status').textContent=error.message}
  finally{b.disabled=false}
};
el('kit-sign-in').onclick=()=>{returnAfterLogin=true;el('account-sign-in').click()};
document.addEventListener('orcs-tab',event=>{if(event.detail==='sst-kits')load();else if(el('kit-dialog').open)el('kit-dialog').close()});
document.addEventListener('orcs-session',()=>{
  ++loadVersion;overview=null;pending=null;
  if(el('kit-dialog').open)el('kit-dialog').close();
  render();
  if(returnAfterLogin&&token()){returnAfterLogin=false;el('sst-kits-tab').click()}else load();
});
document.addEventListener('DOMContentLoaded',load);
})();