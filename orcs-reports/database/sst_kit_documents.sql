-- Private evidence files for existing SST BreakFix kits. No changes to kit custody or stock.
insert into storage.buckets (id,name,public,file_size_limit,allowed_mime_types)
values ('orcs-sst-kit-documents','orcs-sst-kit-documents',false,3145728,array['application/pdf','image/jpeg','image/png']);

create function orcs_private.can_access_kit_document(object_name text)
returns boolean language sql stable security definer set search_path = '' as $$
  select exists (
    select 1 from public.orcs_sst_members AS member
    where member.user_id=(select auth.uid()) and member.active and member.is_kit_admin
  ) and case
    when object_name ~ '^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}/[0-9a-f]{32}_[A-Za-z0-9_-][A-Za-z0-9_.-]{0,119}\.(pdf|jpg|png)$'
    then exists (
      select 1 from public.orcs_sst_kits AS kit
      where kit.id=split_part(object_name,'/',1)::uuid
    ) else false end;
$$;
revoke all on function orcs_private.can_access_kit_document(text) from public, anon;
grant execute on function orcs_private.can_access_kit_document(text) to authenticated;
create policy "Kit administrators read documents" on storage.objects
for select to authenticated
using (bucket_id='orcs-sst-kit-documents' and orcs_private.can_access_kit_document(name));
create policy "Kit administrators attach documents" on storage.objects
for insert to authenticated
with check (bucket_id='orcs-sst-kit-documents' and orcs_private.can_access_kit_document(name));
