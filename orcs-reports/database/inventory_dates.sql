-- Actual movement date may be corrected by an active admin/owner.
-- Recorded timestamps and movement ownership remain immutable; each correction has its own audit event.
alter table public.orcs_inventory_events add column effective_at timestamptz;
CREATE OR REPLACE FUNCTION orcs_private.inventory_action(p_action text, p_data jsonb, p_request_id uuid)
 RETURNS jsonb
 LANGUAGE plpgsql
 SECURITY DEFINER
 SET search_path TO ''
AS $function$
declare uid uuid:=auth.uid(); item public.orcs_inventory_items; previous public.orcs_inventory_events; new_status text; sid text; effective_date date; v_effective_at timestamptz;
begin
 if uid is null or not exists(select 1 from public.orcs_sst_members where user_id=uid and active) then raise exception 'Approved technician access required' using errcode='42501'; end if;
 if p_request_id is null or jsonb_typeof(p_data) is distinct from 'object' or p_action not in ('add','install','uninstall','return','restock') or p_action is null then raise exception 'Invalid inventory request'; end if;
 if p_data ? 'effective_date' then
  if not exists(select 1 from public.orcs_sst_members where user_id=uid and active and account_role in ('owner','admin')) then raise exception 'Administrator access required' using errcode='42501'; end if;
  if p_action not in ('add','install') or coalesce(p_data->>'effective_date','') !~ '^[0-9]{4}-[0-9]{2}-[0-9]{2}$' then raise exception 'Invalid movement date' using errcode='22023'; end if;
  effective_date:=(p_data->>'effective_date')::date;
  if effective_date>(now() at time zone 'America/Toronto')::date or effective_date<'1900-01-01'::date then raise exception 'Invalid movement date' using errcode='22023'; end if;
  v_effective_at:=(effective_date+(now() at time zone 'America/Toronto')::time) at time zone 'America/Toronto';
 end if;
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
 insert into public.orcs_inventory_events(item_id,owner_id,request_id,action,payload,snapshot,effective_at) values(item.id,uid,p_request_id,p_action,p_data,to_jsonb(item),v_effective_at);
 return to_jsonb(item);
end $function$;

create function orcs_private.inventory_correct_date(p_event uuid,p_date date,p_expected timestamptz)
returns jsonb language plpgsql security definer set search_path='' as $$
declare actor uuid:=auth.uid(); ev public.orcs_inventory_events; old_time timestamptz; new_time timestamptz; display_name text;
begin
 if actor is null or not exists(select 1 from public.orcs_sst_members where user_id=actor and active and account_role in ('owner','admin')) then raise exception 'Administrator access required' using errcode='42501'; end if;
 if p_date is null or p_date>(now() at time zone 'America/Toronto')::date or p_date<'1900-01-01'::date then raise exception 'Invalid movement date' using errcode='22023';end if;
 select * into ev from public.orcs_inventory_events where id=p_event and action in ('add','install') for update;
 if not found then raise exception 'Only insertion and installation dates may be corrected' using errcode='22023';end if;
 old_time:=coalesce(ev.effective_at,ev.created_at);
 if old_time is distinct from p_expected then raise exception 'Movement date changed. Refresh the report.' using errcode='40001';end if;
 if p_date=(old_time at time zone 'America/Toronto')::date then return jsonb_build_object('effective_at',old_time);end if;
 new_time:=(p_date+(old_time at time zone 'America/Toronto')::time) at time zone 'America/Toronto';
 select coalesce(nullif(u.raw_user_meta_data->>'display_name',''),u.email,actor::text) into display_name from auth.users u where id=actor;
 update public.orcs_inventory_events set effective_at=new_time where id=ev.id;
 insert into public.orcs_inventory_events(item_id,owner_id,request_id,action,payload,snapshot)
 values(ev.item_id,ev.owner_id,gen_random_uuid(),'date_corrected',
 jsonb_build_object('event_id',ev.id,'movement',ev.action,'previous_at',old_time,'effective_at',new_time,'actor_id',actor,'actor_name',display_name),ev.snapshot);
 return jsonb_build_object('effective_at',new_time);
end $$;
revoke all on function orcs_private.inventory_correct_date(uuid,date,timestamptz) from public,anon;
grant execute on function orcs_private.inventory_correct_date(uuid,date,timestamptz) to authenticated;
create function public.orcs_inventory_correct_date(p_event uuid,p_date date,p_expected timestamptz)
returns jsonb language sql security invoker set search_path='' as $$ select orcs_private.inventory_correct_date(p_event,p_date,p_expected); $$;
revoke all on function public.orcs_inventory_correct_date(uuid,date,timestamptz) from public,anon;
grant execute on function public.orcs_inventory_correct_date(uuid,date,timestamptz) to authenticated;

-- Internal helper for the administrator report, not an exposed RPC.
create function orcs_private.inventory_date_audit(p_item uuid,p_event uuid)
returns jsonb language sql stable security invoker set search_path='' as $$
 select coalesce(jsonb_agg(to_jsonb(a) order by a.created_at desc),'[]'::jsonb)
 from (select e.created_at,e.payload from public.orcs_inventory_events e
       where e.item_id=p_item and e.action='date_corrected' and e.payload->>'event_id'=p_event::text
       order by e.created_at desc,e.id desc limit 50) a;
$$;
revoke all on function orcs_private.inventory_date_audit(uuid,uuid) from public,anon,authenticated;

create or replace function orcs_private.inventory_report(p_kind text default 'inventory',p_owner uuid default null,p_status text default 'held',p_offset integer default 0)
returns jsonb language plpgsql security definer set search_path='' as $$
declare output jsonb; people jsonb; totals jsonb; n bigint; rows jsonb;
begin
 if not exists(select 1 from public.orcs_sst_members where user_id=auth.uid() and active and account_role in ('owner','admin')) then raise exception 'Active administrator access required' using errcode='42501';end if;
 if p_kind not in ('inventory','installations') or p_kind is null or p_offset is null or p_offset<0 or p_offset>1000000 or p_status not in ('held','all','Available','Installed','Return pending','Returned') then raise exception 'Invalid reporting filter' using errcode='22023';end if;
 select coalesce(jsonb_agg(jsonb_build_object('id',m.user_id,'name',coalesce(nullif(u.raw_user_meta_data->>'display_name',''),u.email),'email',u.email,'active',m.active,'installation_events',(select count(*) from public.orcs_inventory_events where owner_id=m.user_id and action='install')+(select count(*) from public.orcs_sst_kit_events where actor_id=m.user_id and action='component_used'),'available',(select count(*) from public.orcs_inventory_items where owner_id=m.user_id and status='Available'),'return_pending',(select count(*) from public.orcs_inventory_items where owner_id=m.user_id and status='Return pending'),'installed',(select count(*) from public.orcs_inventory_items where owner_id=m.user_id and status='Installed'),'returned',(select count(*) from public.orcs_inventory_items where owner_id=m.user_id and status='Returned')) order by u.email),'[]'::jsonb) into people from public.orcs_sst_members m join auth.users u on u.id=m.user_id;
 select jsonb_build_object('available',count(*) filter(where status='Available'),'return_pending',count(*) filter(where status='Return pending'),'installed',count(*) filter(where status='Installed'),'returned',count(*) filter(where status='Returned')) into totals from public.orcs_inventory_items where p_owner is null or owner_id=p_owner;
 if p_kind='inventory' then
  select count(*) into n from public.orcs_inventory_items i where (p_owner is null or i.owner_id=p_owner) and (p_status='all' or p_status='held' and i.status in ('Available','Return pending') or i.status=p_status);
  select coalesce(jsonb_agg(to_jsonb(t)),'[]'::jsonb) into rows from (select i.id,i.owner_id,coalesce(nullif(u.raw_user_meta_data->>'display_name',''),u.email) as technician,u.email,i.product,i.serial,i.active_cn,i.status,i.call_ref,i.rdl,i.updated_at,coalesce(a.effective_at,a.created_at,i.created_at) as inserted_at,a.id as insert_event_id,a.created_at as inserted_recorded_at,
  coalesce(l.effective_at,l.created_at) as installed_at,l.id as install_event_id,l.created_at as installed_recorded_at,orcs_private.inventory_date_audit(i.id,a.id) as insert_audit,orcs_private.inventory_date_audit(i.id,l.id) as install_audit
  from public.orcs_inventory_items i join auth.users u on u.id=i.owner_id
  left join lateral (select id,created_at,effective_at from public.orcs_inventory_events where item_id=i.id and action='add' order by created_at,id limit 1) a on true
  left join lateral (select id,created_at,effective_at from public.orcs_inventory_events where item_id=i.id and action='install' order by created_at desc,id desc limit 1) l on true where (p_owner is null or i.owner_id=p_owner) and (p_status='all' or p_status='held' and i.status in ('Available','Return pending') or i.status=p_status) order by u.email,i.product,i.serial limit 200 offset p_offset) t;
 else
  with events as (
    select e.id::text as id,e.owner_id as technician_id,coalesce(e.effective_at,e.created_at) as created_at,e.created_at as recorded_at,e.snapshot->>'product' as product,e.snapshot->>'serial' as serial,e.snapshot->>'call_ref' as call_ref,e.snapshot->>'rdl' as rdl,'My Inventory'::text as source,i.status as current_status,orcs_private.inventory_date_audit(e.item_id,e.id) as date_audit from public.orcs_inventory_events e left join public.orcs_inventory_items i on i.id=e.item_id where e.action='install'
    union all
    select e.id::text,e.actor_id,e.created_at,e.created_at,e.details->>'product',e.details->>'serial',e.details->>'call_ref',e.details->>'rdl','SST Kit',null::text,'[]'::jsonb from public.orcs_sst_kit_events e where e.action='component_used'
  ) select count(*) into n from events where p_owner is null or technician_id=p_owner;
  with events as (
    select e.id::text as id,e.owner_id as technician_id,coalesce(e.effective_at,e.created_at) as created_at,e.created_at as recorded_at,e.snapshot->>'product' as product,e.snapshot->>'serial' as serial,e.snapshot->>'call_ref' as call_ref,e.snapshot->>'rdl' as rdl,'My Inventory'::text as source,i.status as current_status,orcs_private.inventory_date_audit(e.item_id,e.id) as date_audit from public.orcs_inventory_events e left join public.orcs_inventory_items i on i.id=e.item_id where e.action='install'
    union all
    select e.id::text,e.actor_id,e.created_at,e.created_at,e.details->>'product',e.details->>'serial',e.details->>'call_ref',e.details->>'rdl','SST Kit',null::text,'[]'::jsonb from public.orcs_sst_kit_events e where e.action='component_used'
  ) select coalesce(jsonb_agg(to_jsonb(t)),'[]'::jsonb) into rows from (select e.*,coalesce(nullif(u.raw_user_meta_data->>'display_name',''),u.email) as technician,u.email from events e join auth.users u on u.id=e.technician_id where p_owner is null or e.technician_id=p_owner order by e.created_at desc,e.id limit 200 offset p_offset) t;
 end if;
 return jsonb_build_object('technicians',people,'totals',totals,'rows',rows,'count',n,'next_offset',case when p_offset+200<n then p_offset+200 else null end,'generated_at',now());
end $$;
revoke all on function orcs_private.inventory_report(text,uuid,text,integer) from public,anon;
grant execute on function orcs_private.inventory_report(text,uuid,text,integer) to authenticated;
create or replace function public.orcs_inventory_report(p_kind text default 'inventory',p_owner uuid default null,p_status text default 'held',p_offset integer default 0)
returns jsonb language sql security invoker set search_path='' as $$ select orcs_private.inventory_report(p_kind,p_owner,p_status,p_offset); $$;
revoke all on function public.orcs_inventory_report(text,uuid,text,integer) from public,anon;
grant execute on function public.orcs_inventory_report(text,uuid,text,integer) to authenticated;
