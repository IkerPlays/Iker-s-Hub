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
  github_repo text check (github_repo ~ '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$' and char_length(github_repo) <= 140),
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
  github_repo  text check (github_repo ~ '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$' and char_length(github_repo) <= 140),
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

create or replace function public.is_admin()
returns boolean language sql stable security definer set search_path = ''
as $$ select exists (select 1 from public.admins where user_id = auth.uid()) $$;

-- older versions let users write to items
drop trigger if exists guard_item on public.items;
drop function if exists public.guard_item();

create or replace function public.touch_item()
returns trigger language plpgsql set search_path = ''
as $$ begin new.updated_at := now(); return new; end $$;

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

-- Accepts (publishes it) or rejects a pending proposal, only once.
create or replace function public.review_submission(p_id bigint, p_accept boolean)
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
  if p_accept then
    insert into public.items (owner, type, name, author, description, github_repo, cia_url, dsx_url, version, status)
    values (s.user_id, s.type, s.name, s.author, s.description, s.github_repo, s.cia_url, s.dsx_url, s.version, 'approved')
    returning id into published;
  end if;
  update public.submissions
     set status = case when p_accept then 'approved' else 'rejected' end,
         item_id = published, reviewed_at = now()
   where id = p_id
  returning * into s;
  return s;
end $$;

revoke execute on function public.review_submission(bigint, boolean) from public, anon;
grant execute on function public.review_submission(bigint, boolean) to authenticated, service_role;

alter table public.items enable row level security;
alter table public.submissions enable row level security;
alter table public.admins enable row level security;

drop policy if exists items_read on public.items;
create policy items_read on public.items for select
  using (status = 'approved' or public.is_admin());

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
