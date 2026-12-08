<script lang="ts">
  import type { Event } from 'nostr-tools/pure';
  import { extensionSigner, createKey, importKey, savedSigner, forgetKey, type Signer } from './lib/auth';
  import { watchPosts, publishPost, watchModeration, publishModeration, watchVotes, publishVote, score, type Decision, type Votes } from './lib/forum';
  import Thread from './Thread.svelte';
  import Backup from './Backup.svelte';
  const COMMUNITY: Record<string, string[]> = {
<<<<<<< HEAD
    communitytest: ['keys'], }; //dict consisting of <community-name(must be lowercase), list[moderator-keys]> 'keys' is a placeholder
=======
    communitytest: ['060f46a96473765cc229642911292703a6999cb1d330ee7db8572430ebd4c0a8'],
    python: ['060f46a96473765cc229642911292703a6999cb1d330ee7db8572430ebd4c0a8'],
    gaming: ['060f46a96473765cc229642911292703a6999cb1d330ee7db8572430ebd4c0a8'],
  }; // change to something of your own (lowercase)


>>>>>>> 286c089 (add communities)
  let signer = $state.raw<Signer | null>(savedSigner());
  let relayText = $state('wss://relay.damus.io\nwss://nos.lol');
  let relays = $state.raw(parseRelays('wss://relay.damus.io\nwss://nos.lol'));
  let currentName = $state(window.location.hash.slice(1) || Object.keys(COMMUNITY)[0]);
  let moderators = $derived(COMMUNITY[currentName] ?? [])
  let posts = $state.raw<Event[]>([]);
  let nsec = $state('');
  let title = $state('');
  let body = $state('');
  let status = $state('');
  let busy = $state(false);
  let openId = $state('');
  let decisions = $state.raw(new Map<string, Decision>());
  let currentName = $state(window.location.hash.slice(1) || Object.keys(COMMUNITY)[0]);
  let moderators = $derived(COMMUNITY[currentName] ?? []);
  let isMod = $derived(signer !== null && moderators.includes(signer.pubkey));
  let votes = $state.raw<Votes>(new Map());
  let mining = $state.raw(new Set<string>());

  // "Hot" ranking: ten times the score is worth about 12.5 hours of freshness.
  function hot(p: Event): number {
    const s = score(votes, p.id);
    return Math.sign(s) * Math.log10(Math.max(Math.abs(s), 1)) + p.created_at / 45000;
  }

  let visiblePosts = $derived(
    posts.filter((p) => isMod || !decisions.get(p.id)?.hidden).sort((a, b) => hot(b) - hot(a)),
  );

  $effect(() => {
    votes = new Map();
    return watchVotes(relays, currentName, (v) => (votes = v));
  });

  async function vote(target: Event, value: 1 | -1) {
    if (!signer || mining.has(target.id)) return;
    const current = votes.get(target.id)?.get(signer.pubkey);
    const next = current?.value === value ? 0 : value;
    mining = new Set(mining).add(target.id);
    try {
      await publishVote(relays, currentName, signer, target, next, current?.at);
    } catch (err) {
      alert((err as Error).message);
    } finally {
      mining = new Set([...mining].filter((id) => id !== target.id));
    }
  }

  $effect(() => {
    decisions = new Map();
    return watchModeration(relays, moderators, (d) => (decisions = d));
  });

  async function toggleHidden(id: string) {
    if (!signer) return;
    const current = decisions.get(id);
    try {
      await publishModeration(relays, signer, id, !current?.hidden, current?.at);
      status = '';
    } catch (err) {
      status = (err as Error).message;
      alert(status);
    }
  }

  function parseRelays(text: string): string[] {
    return text.split(/\s+/).filter((u) => /^wss?:\/\//.test(u));
  }

  // Resubscribe whenever the relay list changes.
  $effect(() => {
    const seen = new Map<string, Event>();
    posts = [];
    return watchPosts(relays, currentName, (e) => {
      seen.set(e.id, e);
      posts = [...seen.values()].sort((a, b) => b.created_at - a.created_at);
    });
  });
<<<<<<< HEAD
  function switchTo(name:string)
  {
    currentName = name
    window.location.hash = name;
    openId = ""
    title = ""
    body = ""
    status = ""
    onclick={() => switchTo(name)};
=======
  function switchTo(name: string) {
    currentName = name;
    window.location.hash = name;
    openId = title = body = status = '';
>>>>>>> 286c089 (add communities)
  }
  async function signIn(get: () => Signer | Promise<Signer>) {
    try {
      signer = await get();
      status = '';
      nsec = '';
    } catch (err) {
      status = (err as Error).message;
    }
  }

  function signOut() {
    if (signer?.backup && !confirm('Have you saved your secret key? It cannot be recovered.')) return;
    forgetKey();
    signer = null;
  }

  async function submit(e: SubmitEvent) {
    e.preventDefault();
    if (!signer || !title.trim()) return;
    busy = true;
    try {
      const n = await publishPost(relays, currentName, signer, title.trim(), body);
      status = `Saved to ${n} of ${relays.length} relays`;
      title = body = '';
    } catch (err) {
      status = (err as Error).message;
    } finally {
      busy = false;
    }
  }

  const titleOf = (e: Event) => e.tags.find((t) => t[0] === 'title')?.[1] ?? '(untitled)';
</script>

<main>
<<<<<<< HEAD
  <h1>t/{COMMUNITY}</h1>
  {#each Object.keys(COMMUNITY) as name}
    <button onclick={() => (currentName = name)}>{name}</button>
    {/each}
=======
  <h1>t/{currentName}</h1>
  {#each Object.keys(COMMUNITY) as name}
    <button onclick={() => switchTo(name)}>{name}</button>
  {/each}

>>>>>>> 286c089 (add communities)
  {#if signer}
    <p>Signed in as {signer.pubkey.slice(0, 8)} <button onclick={signOut}>Sign out</button></p>
    <details><summary>Your public key (safe to share)</summary><code>{signer.pubkey}</code></details>
    {#if signer.backup}
      <details><summary>Back up your secret key (never share it)</summary><code>{signer.backup}</code></details>
    {/if}
    <form onsubmit={submit}>
      <input bind:value={title} placeholder="Title" />
      <textarea bind:value={body} placeholder="Text"></textarea>
      <button disabled={busy}>Post publicly</button>
    </form>
  {:else}
    <button onclick={() => signIn(extensionSigner)}>Use browser extension</button>
    <button onclick={() => signIn(createKey)}>Create new key</button>
    <input type="password" bind:value={nsec} placeholder="or paste nsec" />
    <button onclick={() => signIn(() => importKey(nsec))}>Import</button>
  {/if}

  <p role="status">{status}</p>

  <details>
    <summary>Relays</summary>
    <textarea bind:value={relayText}></textarea>
    <button onclick={() => (relays = parseRelays(relayText))}>Apply</button>
    <Backup {relays} {decisions} />
  </details>

  {#each visiblePosts as post (post.id)}
    <article>
      <h2>{titleOf(post)}</h2>
      {#if isMod}
        {#if decisions.get(post.id)?.hidden}<strong>Hidden from others</strong>{/if}
        <button onclick={() => toggleHidden(post.id)}>{decisions.get(post.id)?.hidden ? 'Unhide' : 'Hide'}</button>
      {/if}
      <small>{post.pubkey.slice(0, 8)} · {new Date(post.created_at * 1000).toLocaleString()}</small>
      <p>{post.content}</p>
      <div>
        <button onclick={() => vote(post, 1)} disabled={!signer || mining.has(post.id)} aria-label="Upvote"
          aria-pressed={votes.get(post.id)?.get(signer?.pubkey ?? '')?.value === 1}>▲</button>
        {score(votes, post.id)}
        <button onclick={() => vote(post, -1)} disabled={!signer || mining.has(post.id)} aria-label="Downvote"
          aria-pressed={votes.get(post.id)?.get(signer?.pubkey ?? '')?.value === -1}>▼</button>
        {#if mining.has(post.id)}<small>working…</small>{/if}
      </div>
      <button onclick={() => (openId = openId === post.id ? '' : post.id)}>
        {openId === post.id ? 'Hide comments' : 'Comments'}
      </button>
      {#if openId === post.id}
        <Thread {post} {relays} {signer} {decisions} {isMod} {toggleHidden} {votes} {mining} {vote} />
      {/if}
    </article>
  {:else}
    <p>No posts yet.</p>
  {/each}
</main>

<style>
  main { max-width: 40rem; margin: 0 auto; padding: 1rem; font-family: system-ui, sans-serif; }
  input, textarea { display: block; width: 100%; box-sizing: border-box; margin: 0.5rem 0; padding: 0.5rem; }
  button[aria-pressed='true'] { background: #ff8a3d; }
  article, code { overflow-wrap: anywhere; }
  article { border-top: 1px solid #ccc; }
  article p { white-space: pre-wrap; }
</style>
