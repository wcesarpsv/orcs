-- Confirmed reconciliation fills missing CNs on the owner's existing held inventory only.
-- The entire batch succeeds or fails; no status, ownership, SN, or prior events are changed.
create function orcs_private.inventory_fill_cns(p_items jsonb)
returns jsonb language plpgsql security definer set search_path='' as $$
declare uid uuid:=auth.uid(); row_data jsonb; item public.orcs_inventory_items; saved integer:=0; unchanged integer:=0; target_cn text; expected_rev integer;
begin
 if uid is null or not exists(select 1 from public.orcs_sst_members where user_id=uid and active) then raise exception 'Approved technician access required' using errcode='42501';end if;
 if jsonb_typeof(p_items) is distinct from 'array' then raise exception 'Invalid CN batch' using errcode='22023';end if;
 if jsonb_array_length(p_items) not between 1 and 200 then raise exception 'Invalid CN batch size' using errcode='22023';end if;
 if (select count(distinct e->>'id') from jsonb_array_elements(p_items) e)<>jsonb_array_length(p_items) or (select count(distinct e->>'serial') from jsonb_array_elements(p_items) e)<>jsonb_array_length(p_items) then raise exception 'Duplicate or missing item' using errcode='22023';end if;
 for row_data in select e from jsonb_array_elements(p_items) e order by e->>'id' loop
  target_cn:=row_data->>'active_cn';
  if jsonb_typeof(row_data) is distinct from 'object' or coalesce(target_cn,'') !~ '^([GS][0-9]{5}|L[0-9]{6})$' or coalesce(row_data->>'revision','') !~ '^[1-9][0-9]{0,9}$' then raise exception 'Invalid CN or revision' using errcode='22023';end if;
  expected_rev:=(row_data->>'revision')::integer;
  select * into item from public.orcs_inventory_items where id=(row_data->>'id')::uuid and owner_id=uid and serial=(row_data->>'serial') for update;
  if not found then raise exception 'Inventory item unavailable' using errcode='42501';end if;
  if item.status not in ('Available','Return pending') then raise exception 'revision_conflict' using errcode='40001';end if;
  -- Idempotent retry after a lost response; never overwrite a different existing CN.
  if item.active_cn=target_cn then unchanged:=unchanged+1;continue;end if;
  if item.revision<>expected_rev or item.active_cn<>'' then raise exception 'revision_conflict' using errcode='40001';end if;
  update public.orcs_inventory_items set active_cn=target_cn,revision=revision+1,updated_at=now() where id=item.id returning * into item;
  insert into public.orcs_inventory_events(item_id,owner_id,request_id,action,payload,snapshot)
   values(item.id,uid,gen_random_uuid(),'cn_added',jsonb_build_object('previous_cn','','active_cn',target_cn,'source','warehouse_inventory_check','actor_id',uid),to_jsonb(item));
  saved:=saved+1;
 end loop;
 return jsonb_build_object('saved',saved,'unchanged',unchanged);
end $$;
revoke all on function orcs_private.inventory_fill_cns(jsonb) from public,anon;
grant execute on function orcs_private.inventory_fill_cns(jsonb) to authenticated;
create function public.orcs_inventory_fill_cns(p_items jsonb)
returns jsonb language sql security invoker set search_path='' as $$ select orcs_private.inventory_fill_cns(p_items); $$;
revoke all on function public.orcs_inventory_fill_cns(jsonb) from public,anon;
grant execute on function public.orcs_inventory_fill_cns(jsonb) to authenticated;
