import { SimplePool } from 'nostr-tools/pool';
import type { Event, EventTemplate } from 'nostr-tools/pure';
import type { Signer } from './auth';

const THREAD = 11; // NIP-7D thread
const COMMENT = 1111; // NIP-22 comment
const LABEL = 1985; // NIP-32 label, used for moderation
const MOD = 'nostrforum.mod';
const pool = new SimplePool();

export function watchPosts(relays: string[], community: string, onPost: (e: Event) => void): () => void {
  const sub = pool.subscribeMany(relays, { kinds: [THREAD], '#t': [community], limit: 50 }, { onevent: onPost });
  return () => sub.close();
}

async function send(relays: string[], signer: Signer, template: Omit<EventTemplate, 'created_at'>, after = 0): Promise<number> {
  // `after` makes sure a newer decision always has a later timestamp than the one it replaces.
  const created_at = Math.max(Math.floor(Date.now() / 1000), after + 1);
  const event = await signer.sign({ ...template, created_at });
  const results = await Promise.allSettled(pool.publish(relays, event));
  const ok = results.filter(
    (r) => r.status === 'fulfilled' && !String(r.value).startsWith('connection failure'),
  ).length;
  if (ok === 0) throw new Error('No relay accepted it');
  return ok;
}

export function publishPost(
  relays: string[], community: string, signer: Signer, title: string, body: string,
): Promise<number> {
  return send(relays, signer, { kind: THREAD, tags: [['title', title], ['t', community]], content: body });
}

export function watchComments(relays: string[], postId: string, onComment: (e: Event) => void): () => void {
  const sub = pool.subscribeMany(relays, { kinds: [COMMENT], '#E': [postId] }, { onevent: onComment });
  return () => sub.close();
}

// Uppercase tags point at the post, lowercase tags at the thing being replied to.
export function publishComment(
  relays: string[], signer: Signer, post: Event, parent: Event, text: string,
): Promise<number> {
  return send(relays, signer, {
    kind: COMMENT,
    tags: [
      ['E', post.id, '', post.pubkey], ['K', String(post.kind)], ['P', post.pubkey],
      ['e', parent.id, '', parent.pubkey], ['k', String(parent.kind)], ['p', parent.pubkey],
    ],
    content: text,
  });
}

export interface Decision { hidden: boolean; at: number }

// Reports the newest moderator decision for each post or comment.
export function watchModeration(
  relays: string[], moderators: string[], onChange: (decisions: Map<string, Decision>) => void,
): () => void {
  if (moderators.length === 0) return () => {};
  const decisions = new Map<string, Decision>();
  const sub = pool.subscribeMany(relays, { kinds: [LABEL], authors: moderators, '#L': [MOD] }, {
    onevent: (e) => {
      // Never trust a relay to have applied the author filter.
      if (!moderators.includes(e.pubkey)) return;
      const target = e.tags.find((t) => t[0] === 'e')?.[1];
      const action = e.tags.find((t) => t[0] === 'l' && t[2] === MOD)?.[1];
      if (!target || (action !== 'hide' && action !== 'show')) return;
      if ((decisions.get(target)?.at ?? 0) >= e.created_at) return;
      decisions.set(target, { hidden: action === 'hide', at: e.created_at });
      onChange(new Map(decisions));
    },
  });
  return () => sub.close();
}

export function publishModeration(
  relays: string[], signer: Signer, targetId: string, hide: boolean, after = 0,
): Promise<number> {
  return send(relays, signer, {
    kind: LABEL,
    tags: [['L', MOD], ['l', hide ? 'hide' : 'show', MOD], ['e', targetId]],
    content: '',
  }, after);
}
