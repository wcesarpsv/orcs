-- The kit workflow tracks serialized components, not documents.
-- Never delete a user attachment: refuse rollback if this bucket contains files.
lock table storage.objects in share row exclusive mode;
do $$ begin
  if exists(select 1 from storage.objects where bucket_id='orcs-sst-kit-documents') then
    raise exception 'Kit document bucket is not empty; stop and preserve its contents.';
  end if;
end $$;
drop policy if exists "Kit administrators read documents" on storage.objects;
drop policy if exists "Kit administrators attach documents" on storage.objects;
drop function if exists orcs_private.can_access_kit_document(text);
delete from storage.buckets where id='orcs-sst-kit-documents';
