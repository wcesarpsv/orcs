begin;
select set_config('test.cn_a',gen_random_uuid()::text,true),set_config('test.cn_b',gen_random_uuid()::text,true);
insert into auth.users(id,email) values(current_setting('test.cn_a')::uuid,'cn-a@example.invalid'),(current_setting('test.cn_b')::uuid,'cn-b@example.invalid');
insert into public.orcs_sst_members(user_id,active) values(current_setting('test.cn_a')::uuid,true),(current_setting('test.cn_b')::uuid,true);
set local role authenticated;
select set_config('request.jwt.claim.sub',current_setting('test.cn_a'),true);
do $$ declare i jsonb; j jsonb; batch jsonb; r jsonb; begin
 i:=public.orcs_inventory_action('add','{"product":"PIN PAD","serial":"P9999961","status":"Available"}',gen_random_uuid());
 j:=public.orcs_inventory_action('add','{"product":"PIN PAD","serial":"P9999962","status":"Available","active_cn":"G12345"}',gen_random_uuid());
 batch:=jsonb_build_array(jsonb_build_object('id',i->>'id','serial',i->>'serial','revision',1,'active_cn','G12346'));
 perform set_config('test.cn_batch',batch::text,true);
 r:=public.orcs_inventory_fill_cns(batch);
 if (r->>'saved')::int<>1 or (select active_cn from public.orcs_inventory_items where id=(i->>'id')::uuid)<>'G12346' then raise exception 'CN not saved';end if;
 if (select status from public.orcs_inventory_items where id=(i->>'id')::uuid)<>'Available' or (select revision from public.orcs_inventory_items where id=(i->>'id')::uuid)<>2 then raise exception 'Stock state incorrect';end if;
 r:=public.orcs_inventory_fill_cns(batch);if (r->>'unchanged')::int<>1 then raise exception 'Retry not idempotent';end if;
 if (select count(*) from public.orcs_inventory_events where item_id=(i->>'id')::uuid and action='cn_added')<>1 then raise exception 'Audit not recorded or duplicated';end if;
 begin perform public.orcs_inventory_fill_cns(jsonb_build_array(jsonb_build_object('id',j->>'id','serial',j->>'serial','revision',1,'active_cn','G99999')));raise exception 'Overwrote existing CN';exception when serialization_failure then null;end;
 begin perform public.orcs_inventory_fill_cns(jsonb_build_array(jsonb_build_object('id',i->>'id','serial','P9999999','revision',2,'active_cn','G12346')));raise exception 'Incorrect serial accepted';exception when insufficient_privilege then null;end;
 j:=public.orcs_inventory_action('add','{"product":"PIN PAD","serial":"P9999963","status":"Available"}',gen_random_uuid());
 begin perform public.orcs_inventory_fill_cns(jsonb_build_array(jsonb_build_object('id',j->>'id','serial',j->>'serial','revision',1,'active_cn','G99999'),jsonb_build_object('id',i->>'id','serial',i->>'serial','revision',1,'active_cn','G99999')));raise exception 'Invalid batch accepted';exception when serialization_failure then null;end;
 if (select active_cn from public.orcs_inventory_items where id=(j->>'id')::uuid)<>'' then raise exception 'Partial batch write';end if;
end $$;
select set_config('request.jwt.claim.sub',current_setting('test.cn_b'),true);
do $$ begin
 begin perform public.orcs_inventory_fill_cns(current_setting('test.cn_batch')::jsonb);raise exception 'Other owner CN update accepted';exception when insufficient_privilege then null;end;
end $$;
set local role anon;
do $$ begin
 begin perform public.orcs_inventory_fill_cns(current_setting('test.cn_batch')::jsonb);raise exception 'Anonymous CN update accepted';exception when insufficient_privilege then null;end;
end $$;
rollback;
