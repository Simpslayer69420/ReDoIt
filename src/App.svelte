<script lang="ts">
  import type { Event } from 'nostr-tools/pure';
  import { extensionSigner, createKey, importKey, savedSigner, forgetKey, type Signer } from './lib/auth';
  import { watchPosts, publishPost, watchModeration, publishModeration, type Decision } from './lib/forum';
  import Thread from './Thread.svelte';

  const COMMUNITY = 'nostrforumtest'; // change to something of your own (lowercase)
  const MODERATORS: string[] = []; // paste public keys here, e.g. ['3bf0c6...']

  let signer = $state.raw<Signer | null>(savedSigner());
  let relayText = $state('wss://relay.damus.io\nwss://nos.lol');
  let relays = $state.raw(parseRelays('wss://relay.damus.io\nwss://nos.lol'));
  let posts = $state.raw<Event[]>([]);
  let nsec = $state('');
  let title = $state('');
  let body = $state('');
  let status = $state('');
  let busy = $state(false);
  let openId = $state('');
  let decisions = $state.raw(new Map<string, Decision>());

  let isMod = $derived(signer !== null && MODERATORS.includes(signer.pubkey));
  let visiblePosts = $derived(posts.filter((p) => isMod || !decisions.get(p.id)?.hidden));

  $effect(() => {
    decisions = new Map();
    return watchModeration(relays, MODERATORS, (d) => (decisions = d));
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
    return watchPosts(relays, COMMUNITY, (e) => {
      seen.set(e.id, e);
      posts = [...seen.values()].sort((a, b) => b.created_at - a.created_at);
    });
  });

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
      const n = await publishPost(relays, COMMUNITY, signer, title.trim(), body);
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
  <h1>t/{COMMUNITY}</h1>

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
      <button onclick={() => (openId = openId === post.id ? '' : post.id)}>
        {openId === post.id ? 'Hide comments' : 'Comments'}
      </button>
      {#if openId === post.id}
        <Thread {post} {relays} {signer} {decisions} {isMod} {toggleHidden} />
      {/if}
    </article>
  {:else}
    <p>No posts yet.</p>
  {/each}
</main>

<style>
  main { max-width: 40rem; margin: 0 auto; padding: 1rem; font-family: system-ui, sans-serif; }
  input, textarea { display: block; width: 100%; box-sizing: border-box; margin: 0.5rem 0; padding: 0.5rem; }
  article, code { overflow-wrap: anywhere; }
  article { border-top: 1px solid #ccc; }
  article p { white-space: pre-wrap; }
</style>
