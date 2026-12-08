<script lang="ts">
  import type { Event } from 'nostr-tools/pure';
  import type { Signer } from './lib/auth';
  import { watchComments, publishComment, score, type Decision, type Votes } from './lib/forum';

  let { post, relays, signer, decisions, isMod, toggleHidden, votes, mining, vote }: {
    post: Event;
    relays: string[];
    signer: Signer | null;
    decisions: Map<string, Decision>;
    isMod: boolean;
    toggleHidden: (id: string) => void;
    votes: Votes;
    mining: Set<string>;
    vote: (target: Event, value: 1 | -1) => void;
  } = $props();

  let comments = $state.raw<Event[]>([]);
  let replyTo = $state(''); // '' means replying to the post itself
  let draft = $state('');
  let status = $state('');
  let busy = $state(false);

  $effect(() => {
    const seen = new Map<string, Event>();
    comments = [];
    return watchComments(relays, post.id, (e) => {
      seen.set(e.id, e);
      comments = [...seen.values()].sort((a, b) => a.created_at - b.created_at);
    });
  });

  // Group by parent. Replies whose parent hasn't arrived show at the top level.
  let children = $derived.by(() => {
    const ids = new Set(comments.map((c) => c.id));
    const map = new Map<string, Event[]>();
    for (const c of comments) {
      const parent = c.tags.find((t) => t[0] === 'e')?.[1] ?? '';
      const key = ids.has(parent) ? parent : '';
      map.set(key, [...(map.get(key) ?? []), c]);
    }
    return map;
  });

  function startReply(id: string) {
    replyTo = id;
    draft = '';
    status = '';
  }

  async function submit(e: SubmitEvent) {
    e.preventDefault();
    if (!signer || !draft.trim()) return;
    const parent = comments.find((c) => c.id === replyTo) ?? post;
    busy = true;
    try {
      await publishComment(relays, signer, post, parent, draft.trim());
      startReply('');
    } catch (err) {
      status = (err as Error).message;
    } finally {
      busy = false;
    }
  }
</script>

{#snippet form()}
  <form onsubmit={submit}>
    <textarea bind:value={draft} placeholder="Write a reply"></textarea>
    <button disabled={busy}>Reply publicly</button>
    <span role="status">{status}</span>
  </form>
{/snippet}

{#snippet branch(parentId: string)}
  {#each [...(children.get(parentId) ?? [])].sort((a, b) => score(votes, b.id) - score(votes, a.id)) as c (c.id)}
    <div class="comment">
      <small>{c.pubkey.slice(0, 8)} · {new Date(c.created_at * 1000).toLocaleString()}</small>
      {#if decisions.get(c.id)?.hidden && !isMod}
        <p><em>[removed by moderator]</em></p>
      {:else}
        {#if decisions.get(c.id)?.hidden}<strong>Hidden from others</strong>{/if}
        <p>{c.content}</p>
      {/if}
      <div>
        <button onclick={() => vote(c, 1)} disabled={!signer || mining.has(c.id)} aria-label="Upvote"
          aria-pressed={votes.get(c.id)?.get(signer?.pubkey ?? '')?.value === 1}>▲</button>
        {score(votes, c.id)}
        <button onclick={() => vote(c, -1)} disabled={!signer || mining.has(c.id)} aria-label="Downvote"
          aria-pressed={votes.get(c.id)?.get(signer?.pubkey ?? '')?.value === -1}>▼</button>
        {#if mining.has(c.id)}<small>working…</small>{/if}
      </div>
      {#if isMod}
        <button onclick={() => toggleHidden(c.id)}>{decisions.get(c.id)?.hidden ? 'Unhide' : 'Hide'}</button>
      {/if}
      {#if signer}
        {#if replyTo === c.id}
          {@render form()}
          <button onclick={() => startReply('')}>Cancel</button>
        {:else}
          <button onclick={() => startReply(c.id)}>Reply</button>
        {/if}
      {/if}
      {@render branch(c.id)}
    </div>
  {/each}
{/snippet}

{#if !signer}
  <p>Sign in to reply.</p>
{:else if replyTo === ''}
  {@render form()}
{/if}

{@render branch('')}

<style>
  .comment { border-left: 2px solid #ccc; padding-left: 0.75rem; margin-top: 0.75rem; }
  button[aria-pressed='true'] { background: #ff8a3d; }
  p { white-space: pre-wrap; margin: 0.25rem 0; }
  textarea { display: block; width: 100%; box-sizing: border-box; margin: 0.5rem 0; padding: 0.5rem; }
</style>
