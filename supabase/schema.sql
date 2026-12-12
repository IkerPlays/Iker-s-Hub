-- Iker's Hub. Paste the whole file into Supabase > SQL Editor and run it.
-- It is safe to run more than once.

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

create table if not exists public.admins (
  user_id uuid primary key references auth.users(id) on delete cascade
);

create or replace function public.is_admin()
returns boolean language sql stable security definer set search_path = ''
as $$ select exists (select 1 from public.admins where user_id = auth.uid()) $$;

-- Only an admin can approve something or mark it as Iker's. Any change to what
-- people download sends the entry back to review.
create or replace function public.guard_item()
returns trigger language plpgsql security definer set search_path = ''
as $$
begin
  new.updated_at := now();
  -- the SQL editor and service role have no user: trusted
  if auth.uid() is null or public.is_admin() then
    return new;
  end if;
  if tg_op = 'INSERT' then
    if (select count(*) from public.items where owner = auth.uid() and status = 'pending') >= 20 then
      raise exception 'Demasiados envios pendientes de revision';
    end if;
    new.owner := auth.uid();
    new.official := false;
    new.status := 'pending';
    new.created_at := now();
  else
    new.owner := old.owner;
    new.official := old.official;
    new.created_at := old.created_at;
    if (new.type, new.name, new.author, new.description, new.github_repo, new.cia_url, new.dsx_url, new.version)
       is distinct from
       (old.type, old.name, old.author, old.description, old.github_repo, old.cia_url, old.dsx_url, old.version) then
      new.status := 'pending';
    else
      new.status := old.status;
    end if;
  end if;
  return new;
end $$;

drop trigger if exists guard_item on public.items;
create trigger guard_item before insert or update on public.items
  for each row execute function public.guard_item();

alter table public.items enable row level security;
alter table public.admins enable row level security;

drop policy if exists items_read on public.items;
create policy items_read on public.items for select
  using (status = 'approved' or owner = auth.uid() or public.is_admin());

drop policy if exists items_insert on public.items;
create policy items_insert on public.items for insert to authenticated
  with check (owner = auth.uid());

drop policy if exists items_update on public.items;
create policy items_update on public.items for update to authenticated
  using (owner = auth.uid() or public.is_admin())
  with check (owner = auth.uid() or public.is_admin());

drop policy if exists items_delete on public.items;
create policy items_delete on public.items for delete to authenticated
  using (owner = auth.uid() or public.is_admin());

drop policy if exists admins_read_own on public.admins;
create policy admins_read_own on public.admins for select to authenticated
  using (user_id = auth.uid());

grant select on public.items to anon, authenticated;
grant insert, update, delete on public.items to authenticated;
grant select on public.admins to authenticated;

-- Iker's Hub itself is updated from GitHub releases, so it is not listed here.

-- AFTER creating your account on the web, make yourself admin (put your email):
-- insert into public.admins select id from auth.users where email = 'tu@email.com'
--   on conflict do nothing;
