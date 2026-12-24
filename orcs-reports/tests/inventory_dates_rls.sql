begin;
select set_config('test.admin',gen_random_uuid()::text,true),set_config('test.tech',gen_random_uuid()::text,true),set_config('test.blocked',gen_random_uuid()::text,true);
insert into auth.users(id,email) values(current_setting('test.admin')::uuid,'dates-admin@example.invalid'),(current_setting('test.tech')::uuid,'dates-tech@example.invalid'),(current_setting('test.blocked')::uuid,'dates-blocked@example.invalid');
insert into public.orcs_sst_members(user_id,account_role,active) values(current_setting('test.admin')::uuid,'admin',true),(current_setting('test.tech')::uuid,'technician',true),(current_setting('test.blocked')::uuid,'admin',false);
set local role authenticated;
select set_config('request.jwt.claim.sub',current_setting('test.tech'),true);
do $$ declare a jsonb; b jsonb; d jsonb:='{"product":"PIN PAD","serial":"P9999971","status":"Available"}'; begin
 begin perform public.orcs_inventory_action('add',d||'{"effective_date":"2026-01-01"}',gen_random_uuid());raise exception 'Technician date override accepted';exception when insufficient_privilege then null;end;
 a:=public.orcs_inventory_action('add',d,gen_random_uuid());
 b:=public.orcs_inventory_action('install',jsonb_build_object('id',a->>'id','revision',1,'call_ref','DATE-TEST','rdl','12345'),gen_random_uuid());
 perform set_config('test.item',a->>'id',true);
 perform set_config('test.add',(select id::text from public.orcs_inventory_events where item_id=(a->>'id')::uuid and action='add'),true);
 perform set_config('test.install',(select id::text from public.orcs_inventory_events where item_id=(a->>'id')::uuid and action='install'),true);
 perform set_config('test.add_time',(select created_at::text from public.orcs_inventory_events where id=current_setting('test.add')::uuid),true);
 perform set_config('test.install_time',(select created_at::text from public.orcs_inventory_events where id=current_setting('test.install')::uuid),true);
 begin perform public.orcs_inventory_correct_date(current_setting('test.add')::uuid,'2026-01-01',current_setting('test.add_time')::timestamptz);raise exception 'Technician correction accepted';exception when insufficient_privilege then null;end;
 begin update public.orcs_inventory_events set effective_at=now();raise exception 'Direct write accepted';exception when insufficient_privilege then null;end;
end $$;
select set_config('request.jwt.claim.sub',current_setting('test.blocked'),true);
do $$ begin
 begin perform public.orcs_inventory_correct_date(current_setting('test.add')::uuid,'2026-01-01',current_setting('test.add_time')::timestamptz);raise exception 'Blocked admin correction accepted';exception when insufficient_privilege then null;end;
end $$;
select set_config('request.jwt.claim.sub',current_setting('test.admin'),true);
do $$ declare d jsonb; a jsonb; b jsonb; begin
 a:=public.orcs_inventory_correct_date(current_setting('test.add')::uuid,'2026-01-01',current_setting('test.add_time')::timestamptz);
 b:=public.orcs_inventory_correct_date(current_setting('test.install')::uuid,'2026-01-02',current_setting('test.install_time')::timestamptz);
 begin perform public.orcs_inventory_correct_date(current_setting('test.add')::uuid,'2026-01-03',current_setting('test.add_time')::timestamptz);raise exception 'Stale correction accepted';exception when serialization_failure then null;end;
 begin perform public.orcs_inventory_correct_date(current_setting('test.add')::uuid,'2099-01-01',(a->>'effective_at')::timestamptz);raise exception 'Future correction accepted';exception when invalid_parameter_value then null;end;
 d:=public.orcs_inventory_report('inventory',current_setting('test.tech')::uuid,'all',0);
 if d->'rows'->0->>'status'<>'Installed' or ((d->'rows'->0->>'inserted_at')::timestamptz at time zone 'America/Toronto')::date<>'2026-01-01' or ((d->'rows'->0->>'installed_at')::timestamptz at time zone 'America/Toronto')::date<>'2026-01-02' then raise exception 'Corrected inventory report wrong';end if;
 d:=public.orcs_inventory_report('installations',current_setting('test.tech')::uuid,'all',0);
 if (d->>'count')::int<>1 or ((d->'rows'->0->>'created_at')::timestamptz at time zone 'America/Toronto')::date<>'2026-01-02' or (d->'rows'->0->>'recorded_at')::timestamptz<>current_setting('test.install_time')::timestamptz then raise exception 'Installation history wrong';end if;
 a:=public.orcs_inventory_action('add','{"product":"PIN PAD","serial":"P9999972","status":"Available","effective_date":"2026-02-01"}',gen_random_uuid());
 b:=public.orcs_inventory_action('install',jsonb_build_object('id',a->>'id','revision',1,'call_ref','DATE-ADMIN','rdl','12345','effective_date','2026-02-02'),gen_random_uuid());
 if (select count(*) from public.orcs_inventory_events where item_id=(a->>'id')::uuid and effective_at is not null)<>2 then raise exception 'Admin initial override missing';end if;
end $$;
select set_config('request.jwt.claim.sub',current_setting('test.tech'),true);
do $$ begin
 if (select count(*) from public.orcs_inventory_events where item_id=current_setting('test.item')::uuid and action='date_corrected' and payload->>'actor_id'=current_setting('test.admin'))<>2 then raise exception 'Correction audit missing';end if;
 if (select created_at from public.orcs_inventory_events where id=current_setting('test.add')::uuid)<>current_setting('test.add_time')::timestamptz then raise exception 'Original timestamp overwritten';end if;
 if (select revision from public.orcs_inventory_items where id=current_setting('test.item')::uuid)<>2 then raise exception 'Stock revision changed';end if;
end $$;
set local role anon;
do $$ begin
 begin perform public.orcs_inventory_correct_date(current_setting('test.add')::uuid,'2026-01-01',current_setting('test.add_time')::timestamptz);raise exception 'Anonymous correction accepted';exception when insufficient_privilege then null;end;
end $$;
rollback;
