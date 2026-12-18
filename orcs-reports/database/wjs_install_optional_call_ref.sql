-- Allow WJS Carmanah installations without a call reference. Keep authorization, RDL, locking and inventory audit intact.
CREATE OR REPLACE FUNCTION orcs_private.inventory_action(p_action text, p_data jsonb, p_request_id uuid)
 RETURNS jsonb
 LANGUAGE plpgsql
 SECURITY DEFINER
 SET search_path TO ''
AS $function$
declare uid uuid:=auth.uid(); item public.orcs_inventory_items; previous public.orcs_inventory_events; new_status text; sid text;
begin
 if uid is null or not exists(select 1 from public.orcs_sst_members where user_id=uid and active) then raise exception 'Approved technician access required' using errcode='42501'; end if;
 if p_request_id is null or jsonb_typeof(p_data) is distinct from 'object' or p_action not in ('add','install','uninstall','return','restock') or p_action is null then raise exception 'Invalid inventory request'; end if;
 perform pg_advisory_xact_lock(hashtextextended('inventory-request:'||p_request_id::text,0));
 select * into previous from public.orcs_inventory_events where request_id=p_request_id;
 if found then
  if previous.owner_id<>uid or previous.action<>p_action or previous.payload<>p_data then raise exception 'Request already used' using errcode='22023'; end if;
  return previous.snapshot;
 end if;
 if p_action='add' then
  sid:=p_data->>'serial';
  if sid is null or p_data->>'status' not in ('Available','Return pending') or p_data->>'status' is null then raise exception 'Invalid new inventory item' using errcode='22023'; end if;
  perform pg_advisory_xact_lock(hashtextextended('inventory-serial:'||sid,0));
  if exists(select 1 from public.orcs_inventory_items where serial=sid) then raise exception 'Serial already registered. Use its existing record.' using errcode='23505'; end if;
  insert into public.orcs_inventory_items(owner_id,serial,product,active_cn,status,notes) values(uid,sid,p_data->>'product',coalesce(p_data->>'active_cn',''),p_data->>'status',coalesce(p_data->>'notes','')) returning * into item;
 else
  select * into item from public.orcs_inventory_items where id=(p_data->>'id')::uuid and owner_id=uid for update;
  if not found then raise exception 'Inventory item unavailable' using errcode='42501'; end if;
  if (p_data->>'revision')::integer is distinct from item.revision then raise exception 'revision_conflict' using errcode='40001'; end if;
  new_status:=case when p_action='install' and item.status='Available' then 'Installed'
    when p_action='uninstall' and item.status='Installed' then 'Return pending'
    when p_action='return' and item.status in ('Available','Return pending') then 'Returned'
    when p_action='restock' and item.status='Returned' then 'Available' else null end;
  if new_status is null then raise exception 'Invalid status transition' using errcode='22023'; end if;
  if p_action in ('install','uninstall') and coalesce(p_data->>'rdl','') !~ '^[0-9]{1,10}$' then raise exception 'Valid RDL required' using errcode='22023'; end if;
  if p_action in ('install','uninstall') and btrim(coalesce(p_data->>'call_ref',''))='' and not (p_action='install' and item.product ilike '%CARMANAH%') then raise exception 'Call reference required' using errcode='22023'; end if;
  update public.orcs_inventory_items set status=new_status,revision=revision+1,updated_at=now(),call_ref=case when p_action in ('install','uninstall') then coalesce(p_data->>'call_ref','') else call_ref end,rdl=case when p_action in ('install','uninstall') then p_data->>'rdl' else rdl end where id=item.id returning * into item;
 end if;
 insert into public.orcs_inventory_events(item_id,owner_id,request_id,action,payload,snapshot) values(item.id,uid,p_request_id,p_action,p_data,to_jsonb(item));
 return to_jsonb(item);
end $function$;
