-- Iker's Hub. Paste the whole file into Supabase > SQL Editor and run it.
-- It is safe to run more than once, also over an older version.
--
-- items        what everybody can download. Only admins write here.
-- submissions  what users propose. An admin accepts or rejects each one.

create table if not exists public.items (
  id          uuid primary key default gen_random_uuid(),
  owner       uuid default auth.uid() references auth.users(id) on delete cascade,
  type        text not null check (type in ('game', 'app')),
  name        text not null check (char_length(name) between 1 and 60),
  author      text not null check (char_length(author) between 1 and 40),
  description text not null default '' check (char_length(description) <= 600),
  github_repo text check (char_length(github_repo) <= 140),
  cia_url     text check (cia_url ~ '^https://[^[:space:]]+$' and char_length(cia_url) <= 700),
  dsx_url     text check (dsx_url ~ '^https://[^[:space:]]+$' and char_length(dsx_url) <= 700),
  version     text not null default '' check (char_length(version) <= 40),
  official    boolean not null default false,   -- true = shown under "Iker's"
  status      text not null default 'pending' check (status in ('pending', 'approved', 'rejected')),
  created_at  timestamptz not null default now(),
  updated_at  timestamptz not null default now(),
  constraint items_has_download check (github_repo is not null or cia_url is not null or dsx_url is not null)
);

create table if not exists public.submissions (
  id           bigint generated always as identity primary key,
  user_id      uuid not null references auth.users(id) on delete cascade,
  type         text not null check (type in ('game', 'app')),
  name         text not null check (char_length(name) between 1 and 60),
  author       text not null check (char_length(author) between 1 and 40),
  description  text not null default '' check (char_length(description) <= 600),
  github_repo  text check (char_length(github_repo) <= 140),
  cia_url      text check (cia_url ~ '^https://[^[:space:]]+$' and char_length(cia_url) <= 700),
  dsx_url      text check (dsx_url ~ '^https://[^[:space:]]+$' and char_length(dsx_url) <= 700),
  version      text not null default '' check (char_length(version) <= 40),
  status       text not null default 'pending' check (status in ('pending', 'approved', 'rejected')),
  issue_number integer unique,
  item_id      uuid references public.items(id) on delete set null,
  created_at   timestamptz not null default now(),
  reviewed_at  timestamptz,
  constraint submissions_has_download check (github_repo is not null or cia_url is not null or dsx_url is not null)
);

create table if not exists public.admins (
  user_id uuid primary key references auth.users(id) on delete cascade
);

-- columns added later; "if not exists" lets this file upgrade an older database
alter table public.items
  add column if not exists icon_url       text,
  add column if not exists screenshots    text[] not null default '{}',
  add column if not exists download_count integer not null default 0;
alter table public.submissions
  add column if not exists icon_url      text,
  add column if not exists screenshots   text[] not null default '{}',
  add column if not exists target_item   uuid references public.items(id) on delete cascade,
  add column if not exists reject_reason text,
  add column if not exists updated_at    timestamptz not null default now();

-- categories, the weekly pick and likes
alter table public.items
  add column if not exists category    text not null default '',
  add column if not exists featured_at timestamptz,
  add column if not exists likes       integer not null default 0,
  add column if not exists dislikes    integer not null default 0;
alter table public.submissions
  add column if not exists category text not null default '';

alter table public.items drop constraint if exists items_category;
alter table public.items add constraint items_category check (category in
  ('', 'action', 'adventure', 'platform', 'puzzle', 'racing', 'rpg', 'strategy', 'sports', 'emulator', 'utility', 'media', 'other'));
alter table public.submissions drop constraint if exists submissions_category;
alter table public.submissions add constraint submissions_category check (category in
  ('', 'action', 'adventure', 'platform', 'puzzle', 'racing', 'rpg', 'strategy', 'sports', 'emulator', 'utility', 'media', 'other'));

-- one like or dislike per account and entry
create table if not exists public.ratings (
  item_id uuid not null references public.items(id) on delete cascade,
  user_id uuid not null default auth.uid() references auth.users(id) on delete cascade,
  value   smallint not null check (value in (-1, 1)),
  primary key (item_id, user_id)
);

create or replace function public.count_ratings()
returns trigger language plpgsql security definer set search_path = ''
as $$
declare
  changed uuid := coalesce(new.item_id, old.item_id);
begin
  update public.items
     set likes = (select count(*) from public.ratings where item_id = changed and value = 1),
         dislikes = (select count(*) from public.ratings where item_id = changed and value = -1)
   where id = changed;
  return null;
end $$;

drop trigger if exists ratings_count on public.ratings;
create trigger ratings_count after insert or update or delete on public.ratings
  for each row execute function public.count_ratings();

-- "this download is broken": only the web server writes them
create table if not exists public.reports (
  id           bigint generated always as identity primary key,
  item_id      uuid not null references public.items(id) on delete cascade,
  user_id      uuid not null references auth.users(id) on delete cascade,
  reason       text not null check (char_length(reason) between 3 and 600),
  issue_number integer,
  created_at   timestamptz not null default now()
);

-- A repository is "user/repo" on GitHub, or "host/path" on the other forges.
alter table public.items drop constraint if exists items_github_repo_check;
alter table public.items drop constraint if exists items_repo;
alter table public.items add constraint items_repo check (
  github_repo ~ '^([A-Za-z0-9_-]+/[A-Za-z0-9_.-]+|gitlab\.com(/[A-Za-z0-9_.-]+){2,}|(codeberg\.org|gitea\.com)/[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+)$');
alter table public.submissions drop constraint if exists submissions_github_repo_check;
alter table public.submissions drop constraint if exists submissions_repo;
alter table public.submissions add constraint submissions_repo check (
  github_repo ~ '^([A-Za-z0-9_-]+/[A-Za-z0-9_.-]+|gitlab\.com(/[A-Za-z0-9_.-]+){2,}|(codeberg\.org|gitea\.com)/[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+)$');

-- Images have to live on a code forge: the web resizes them for the 3DS and must
-- not become a proxy for any address.
create or replace function public.github_images(urls text[])
returns boolean language sql immutable set search_path = ''
as $$
  select coalesce(array_length(urls, 1), 0) <= 4 and not exists (
    select 1 from unnest(urls) as u
    where u is null or char_length(u) > 500
       or u !~ '^https://(github\.com|[a-z0-9-]+\.githubusercontent\.com|gitlab\.com|codeberg\.org|gitea\.com)/[^[:space:]]+$')
$$;

alter table public.items drop constraint if exists items_images;
alter table public.items add constraint items_images check (
  public.github_images(screenshots) and (icon_url is null or public.github_images(array[icon_url])));
alter table public.submissions drop constraint if exists submissions_images;
alter table public.submissions add constraint submissions_images check (
  public.github_images(screenshots) and (icon_url is null or public.github_images(array[icon_url])));

-- one download per person, item and day, so the counter is hard to inflate
create table if not exists public.download_events (
  item_id uuid not null references public.items(id) on delete cascade,
  visitor text not null check (char_length(visitor) between 1 and 80),
  day     date not null default current_date,
  primary key (item_id, visitor, day)
);

create or replace function public.count_download(p_item uuid, p_visitor text)
returns void language plpgsql security definer set search_path = ''
as $$
begin
  insert into public.download_events (item_id, visitor)
  select id, p_visitor from public.items where id = p_item and status = 'approved'
  on conflict do nothing;
  if found then
    update public.items set download_count = download_count + 1 where id = p_item;
  end if;
end $$;

revoke execute on function public.count_download(uuid, text) from public, anon, authenticated;
grant execute on function public.count_download(uuid, text) to service_role;

-- a new date whenever the content changes, so nobody accepts what they have not seen
create or replace function public.touch_submission()
returns trigger language plpgsql set search_path = ''
as $$
begin
  if (new.type, new.name, new.author, new.description, new.github_repo, new.cia_url, new.dsx_url,
      new.version, new.icon_url, new.screenshots, new.category)
     is distinct from
     (old.type, old.name, old.author, old.description, old.github_repo, old.cia_url, old.dsx_url,
      old.version, old.icon_url, old.screenshots, old.category) then
    new.updated_at := clock_timestamp();
  end if;
  return new;
end $$;

drop trigger if exists submissions_touch on public.submissions;
create trigger submissions_touch before update on public.submissions
  for each row execute function public.touch_submission();

create or replace function public.is_admin()
returns boolean language sql stable security definer set search_path = ''
as $$ select exists (select 1 from public.admins where user_id = auth.uid()) $$;

-- older versions let users write to items
drop trigger if exists guard_item on public.items;
drop function if exists public.guard_item();

create or replace function public.touch_item()
returns trigger language plpgsql set search_path = ''
as $$
begin
  -- downloads and likes are not changes to the entry
  if (new.download_count, new.likes, new.dislikes) is not distinct from
     (old.download_count, old.likes, old.dislikes) then
    new.updated_at := now();
  end if;
  return new;
end $$;

drop trigger if exists touch_item on public.items;
create trigger touch_item before update on public.items
  for each row execute function public.touch_item();

-- Stops one account from filling the repository with issues.
create or replace function public.limit_submissions()
returns trigger language plpgsql security definer set search_path = ''
as $$
begin
  if (select count(*) from public.submissions where user_id = new.user_id and status = 'pending') >= 5 then
    raise exception 'Ya tienes 5 propuestas pendientes de revision';
  end if;
  if (select count(*) from public.submissions
      where user_id = new.user_id and created_at > now() - interval '1 day') >= 10 then
    raise exception 'Has enviado demasiadas propuestas hoy';
  end if;
  return new;
end $$;

drop trigger if exists limit_submissions on public.submissions;
create trigger limit_submissions before insert on public.submissions
  for each row execute function public.limit_submissions();

-- Accepts (publishes it) or rejects a pending proposal, only once. A proposal
-- with target_item changes that entry, which must belong to whoever proposed it.
drop function if exists public.review_submission(bigint, boolean);
drop function if exists public.review_submission(bigint, boolean, text);
-- p_seen is the updated_at the reviewer was looking at.
create or replace function public.review_submission(p_id bigint, p_accept boolean, p_reason text default null,
                                                    p_seen timestamptz default null)
returns public.submissions language plpgsql security definer set search_path = ''
as $$
declare
  s public.submissions;
  published uuid;
begin
  -- no user = the server with the secret key (the GitHub workflow) or the SQL editor
  if auth.uid() is not null and not public.is_admin() then
    raise exception 'Solo un admin puede revisar';
  end if;
  select * into s from public.submissions where id = p_id and status = 'pending' for update;
  if not found then
    raise exception 'Esa propuesta no existe o ya estaba revisada';
  end if;
  if p_seen is not null and s.updated_at is distinct from p_seen then
    raise exception 'La propuesta ha cambiado. Vuelve a mirarla antes de decidir';
  end if;
  if p_accept and s.target_item is not null then
    update public.items
       set type = s.type, name = s.name, author = s.author, description = s.description,
           github_repo = s.github_repo, cia_url = s.cia_url, dsx_url = s.dsx_url, version = s.version,
           icon_url = s.icon_url, screenshots = s.screenshots, category = s.category
     where id = s.target_item and owner = s.user_id
    returning id into published;
    if published is null then
      raise exception 'Esa publicacion ya no es de quien propuso el cambio';
    end if;
  elsif p_accept then
    insert into public.items (owner, type, name, author, description, github_repo, cia_url, dsx_url,
                              version, icon_url, screenshots, category, status)
    values (s.user_id, s.type, s.name, s.author, s.description, s.github_repo, s.cia_url, s.dsx_url,
            s.version, s.icon_url, s.screenshots, s.category, 'approved')
    returning id into published;
  end if;
  update public.submissions
     set status = case when p_accept then 'approved' else 'rejected' end,
         item_id = published, reviewed_at = now(),
         reject_reason = case when p_accept then null else left(nullif(btrim(p_reason), ''), 500) end
   where id = p_id
  returning * into s;
  return s;
end $$;

revoke execute on function public.review_submission(bigint, boolean, text, timestamptz) from public, anon;
grant execute on function public.review_submission(bigint, boolean, text, timestamptz) to authenticated, service_role;

alter table public.items enable row level security;
alter table public.submissions enable row level security;
alter table public.admins enable row level security;
alter table public.download_events enable row level security; -- no policies: server only
alter table public.ratings enable row level security;
alter table public.reports enable row level security;

drop policy if exists ratings_own on public.ratings;
create policy ratings_own on public.ratings for all to authenticated
  using (user_id = auth.uid())
  with check (user_id = auth.uid() and
              exists (select 1 from public.items where id = item_id and status = 'approved'));

drop policy if exists reports_read on public.reports;
create policy reports_read on public.reports for select to authenticated
  using (public.is_admin());
drop policy if exists reports_delete on public.reports;
create policy reports_delete on public.reports for delete to authenticated
  using (public.is_admin());

grant select, insert, update, delete on public.ratings to authenticated;
grant select, delete on public.reports to authenticated;
grant select, insert, update on public.reports to service_role;

drop policy if exists items_read on public.items;
create policy items_read on public.items for select
  using (status = 'approved' or owner = auth.uid() or public.is_admin());

drop policy if exists items_insert on public.items;
create policy items_insert on public.items for insert to authenticated
  with check (public.is_admin());

drop policy if exists items_update on public.items;
create policy items_update on public.items for update to authenticated
  using (public.is_admin()) with check (public.is_admin());

drop policy if exists items_delete on public.items;
create policy items_delete on public.items for delete to authenticated
  using (public.is_admin());

-- no insert/update/delete policy: proposals are only created by the web server
drop policy if exists submissions_read on public.submissions;
create policy submissions_read on public.submissions for select to authenticated
  using (user_id = auth.uid() or public.is_admin());

drop policy if exists admins_read_own on public.admins;
create policy admins_read_own on public.admins for select to authenticated
  using (user_id = auth.uid());

grant select on public.items to anon, authenticated;
grant insert, update, delete on public.items to authenticated;
grant select on public.submissions, public.admins to authenticated;
grant select, insert, update on public.items, public.submissions to service_role;

-- Iker's Hub itself is updated from GitHub releases, so it is not listed here.

-- AFTER creating your account on the web, make yourself admin (put your email):
-- insert into public.admins select id from auth.users where email = 'tu@email.com'
--   on conflict do nothing;
