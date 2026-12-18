-- Expose the existing append-only SST kit activity without changing custody rules.
create function orcs_private.kit_technician_name(meta jsonb)
returns text language sql immutable set search_path = '' as $$
  select left(coalesce(nullif(btrim(meta->>'display_name'),''),
                       nullif(btrim(meta->>'full_name'),''),
                       nullif(btrim(meta->>'name'),'')),100);
$$;
revoke all on function orcs_private.kit_technician_name(jsonb) from public, anon, authenticated;

create function orcs_private.snapshot_kit_actor()
returns trigger language plpgsql security definer set search_path = '' as $$
declare technician text;
begin
  select orcs_private.kit_technician_name(u.raw_user_meta_data)
  into technician from auth.users u where u.id=new.actor_id;
  new.details := coalesce(new.details,'{}'::jsonb) || jsonb_build_object('actor_name',technician);
  return new;
end;
$$;
revoke all on function orcs_private.snapshot_kit_actor() from public, anon, authenticated;
create trigger orcs_snapshot_kit_actor
before insert on public.orcs_sst_kit_events
for each row execute function orcs_private.snapshot_kit_actor();

create function orcs_private.kit_movement_history(p_kit uuid, p_before bigint)
returns jsonb language plpgsql stable security definer set search_path = '' as $$
declare
  uid uuid:=auth.uid();
  member public.orcs_sst_members;
  target public.orcs_sst_kits;
  full_access boolean:=false;
  events jsonb;
  result_count integer;
  next_cursor text;
  custody jsonb;
begin
  select * into member from public.orcs_sst_members m where m.user_id=uid and m.active;
  if not found then raise exception 'Approved technician access required' using errcode='42501'; end if;
  if p_before is not null and p_before <= 0 then raise exception 'Invalid history cursor' using errcode='22023'; end if;
  if p_kit is not null then
    select * into target from public.orcs_sst_kits k where k.id=p_kit;
    if not found then raise exception 'Kit not found' using errcode='22023'; end if;
    full_access:=coalesce(member.is_kit_admin or target.holder_id=uid,false);
  end if;
  with chosen as (
    select e.id,e.action,e.created_at,k.kit_number,
      coalesce(nullif(e.details->>'actor_name',''),orcs_private.kit_technician_name(u.raw_user_meta_data)) as technician,
      e.details->>'product' as product,e.details->>'serial' as serial,
      e.details->>'call_ref' as call_ref,e.details->>'rdl' as rdl
    from public.orcs_sst_kit_events e join public.orcs_sst_kits k on k.id=e.kit_id
      left join auth.users u on u.id=e.actor_id
    where (p_kit is null or e.kit_id=p_kit)
      and (full_access or e.actor_id=uid or (e.action='returned' and e.details->>'previous_holder_id'=uid::text))
      and (p_before is null or e.id<p_before)
      and e.action in ('created','collected','returned','component_added','component_used','component_restocked')
    order by e.id desc limit 51
  ), page as (select * from chosen order by id desc limit 50)
  select coalesce((select jsonb_agg(to_jsonb(t) - 'id' order by t.id desc) from page t),'[]'::jsonb),
    (select count(*) from chosen), (select min(id)::text from page)
  into events,result_count,next_cursor;

  if p_kit is null and p_before is null then
    select coalesce(jsonb_object_agg(t.action,jsonb_build_object('kit_number',t.kit_number,'created_at',t.created_at)),'{}'::jsonb)
    into custody from (
      select distinct on (e.action) e.action,k.kit_number,e.created_at
      from public.orcs_sst_kit_events e join public.orcs_sst_kits k on k.id=e.kit_id
      where (e.action='collected' and e.actor_id=uid)
        or (e.action='returned' and coalesce(e.details->>'previous_holder_id',e.actor_id::text)=uid::text)
      order by e.action,e.id desc
    ) t;
  end if;
  return jsonb_build_object('events',events,'next_before',case when result_count>50 then next_cursor end,
    'scope',case when full_access then 'kit' else 'mine' end,'custody',coalesce(custody,'{}'::jsonb));
end;
$$;
revoke all on function orcs_private.kit_movement_history(uuid,bigint) from public, anon;
grant execute on function orcs_private.kit_movement_history(uuid,bigint) to authenticated;

create function public.orcs_sst_kit_history(p_kit uuid default null, p_before bigint default null)
returns jsonb language sql stable security invoker set search_path = '' as $$
  select orcs_private.kit_movement_history(p_kit,p_before);
$$;
revoke all on function public.orcs_sst_kit_history(uuid,bigint) from public, anon;
grant execute on function public.orcs_sst_kit_history(uuid,bigint) to authenticated;

-- The return event also records whose custody ended, even if an administrator confirmed it.
CREATE OR REPLACE FUNCTION public.orcs_sst_kit_action(p_action text, p_data jsonb DEFAULT '{}'::jsonb)
 RETURNS jsonb
 LANGUAGE plpgsql
 SECURITY DEFINER
 SET search_path TO 'public'
AS $function$
declare uid uuid:=auth.uid(); kid uuid; rec public.orcs_sst_kits%rowtype; slot public.orcs_sst_kit_slots%rowtype; missing jsonb; serial_value text; prod text; is_admin boolean; 
begin
 if uid is null or not exists(select 1 from public.orcs_sst_members where user_id=uid and active) then raise exception 'Approved technician required';end if;
 select is_kit_admin into is_admin from public.orcs_sst_members where user_id=uid;
 if p_action='create' then
   if not is_admin then raise exception 'Administrator required';end if;
   insert into public.orcs_sst_kits(kit_number,created_by) values ((p_data->>'kit_number')::integer,uid) returning id into kid;
   insert into public.orcs_sst_kit_events(kit_id,actor_id,action) values(kid,uid,'created');
 elsif p_action in ('collect','return','add_component','use_component','restock') then
   kid:=(p_data->>'kit_id')::uuid;
   select * into rec from public.orcs_sst_kits where id=kid for update;
   if not found then raise exception 'Kit not found';end if;
   if p_action='collect' then
     if rec.holder_id is not null then raise exception 'Kit already assigned';end if;
     select coalesce(jsonb_agg(jsonb_build_object('product',product,'missing_by',missing_by)), '[]'::jsonb) into missing from public.orcs_sst_kit_slots where kit_id=kid and serial is null;
     if missing <> '[]'::jsonb and coalesce((p_data->>'accept_missing')::boolean,false)=false then raise exception 'Explicit missing component acceptance required';end if;
     update public.orcs_sst_kits set holder_id=uid,updated_at=now() where id=kid;
     update public.orcs_sst_kit_slots set restock_owner=uid where kit_id=kid and serial is null;
     insert into public.orcs_sst_kit_events(kit_id,actor_id,action,details) values(kid,uid,'collected',jsonb_build_object('accepted_missing',missing));
   elsif p_action='return' then
     if rec.holder_id is distinct from uid and not is_admin then raise exception 'Only holder can return';end if;
     update public.orcs_sst_kits set holder_id=null,updated_at=now() where id=kid;
     insert into public.orcs_sst_kit_events(kit_id,actor_id,action,details) values(kid,uid,'returned',jsonb_build_object('previous_holder_id',rec.holder_id));
   else
     if rec.holder_id is distinct from uid and not (is_admin and rec.holder_id is null) then raise exception 'Kit must be assigned to you, or unassigned and administered';end if;
     prod:=trim(p_data->>'product'); serial_value:=upper(trim(p_data->>'serial'));
     if prod is null or prod='' then raise exception 'Product required';end if;
     select * into slot from public.orcs_sst_kit_slots where kit_id=kid and product=prod for update;
     if p_action='use_component' then
       if not found or slot.serial is null then raise exception 'Component unavailable';end if;
       if nullif(trim(p_data->>'call_ref'),'') is null or (p_data->>'rdl') !~ '^[0-9]{1,10}$' then raise exception 'Call reference and RDL required';end if;
       update public.orcs_sst_kit_slots set serial=null,missing_since=now(),missing_by=uid,restock_owner=uid,updated_at=now() where id=slot.id;
       insert into public.orcs_sst_kit_events(kit_id,actor_id,action,details) values(kid,uid,'component_used',jsonb_build_object('product',prod,'serial',slot.serial,'call_ref',p_data->>'call_ref','rdl',p_data->>'rdl'));
     else
       if serial_value is null or serial_value='' or length(serial_value)>200 then raise exception 'Valid serial required';end if;
       if exists(select 1 from public.orcs_sst_kit_slots where serial=serial_value and (slot.id is null or id is distinct from slot.id)) then raise exception 'Serial already in another kit';end if;
       if found then
         if slot.serial is not null then raise exception 'Slot already filled';end if;
         update public.orcs_sst_kit_slots set serial=serial_value,missing_since=null,restock_owner=null,updated_at=now() where id=slot.id;
       else
         if p_action='restock' then raise exception 'Missing slot not found';end if;
         insert into public.orcs_sst_kit_slots(kit_id,product,serial) values(kid,prod,serial_value);
       end if;
       insert into public.orcs_sst_kit_events(kit_id,actor_id,action,details) values(kid,uid,case when slot.id is null then 'component_added' else 'component_restocked' end,jsonb_build_object('product',prod,'serial',serial_value,'previous_missing_by',slot.missing_by));
     end if;
   end if;
 else raise exception 'Unknown action';end if;
 return jsonb_build_object('kit_id',kid,'action',p_action);
end $function$;
